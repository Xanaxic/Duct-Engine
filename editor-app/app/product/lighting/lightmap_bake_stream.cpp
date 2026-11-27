#include "lightmap_bake_stream.h"

#include "editor-app/app/product/editor_lightmap_scene.h"
#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/render_residency/lightmap_atlas_residency.h"
#include "engine/rendering/render_runtime/ray_bake_gpu_scene.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/resource/resource_types/lightmap_codec.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <format>
#include <limits>
#include <system_error>
#include <utility>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace duct::editor {
namespace {

constexpr std::uint64_t kPixelBytes = resource::kLightmapTexelBytes;
using Clock = std::chrono::steady_clock;

auto IoError(std::string message) -> Error {
    return {ErrorCode::FileCorrupted, std::move(message), ErrorSubsystem::IO};
}

// Private, write-once scratch mapping. The OS owns its file pages; no atlas-sized heap copy.
class AtlasScratchMapping {
  public:
    AtlasScratchMapping() = default;
    AtlasScratchMapping(const AtlasScratchMapping&) = delete;
    auto operator=(const AtlasScratchMapping&) -> AtlasScratchMapping& = delete;
    ~AtlasScratchMapping() { Close(); }

    auto Create(const std::filesystem::path& path, std::uint64_t bytes) -> Result<void> {
        if (bytes > std::numeric_limits<std::size_t>::max() ||
            bytes > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
            return Result<void>::Err(
                IoError("Staged Lightmap file offsets exceed platform limits"));
        const auto size = static_cast<std::size_t>(bytes);
#if defined(_WIN32)
        const auto file = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                      CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return Result<void>::Err(NativeError("Cannot create Lightmap scratch", GetLastError()));
        path_ = path;
        const auto mapping =
            CreateFileMappingW(file, nullptr, PAGE_READWRITE, static_cast<DWORD>(bytes >> 32),
                               static_cast<DWORD>(bytes), nullptr);
        const auto mapError = mapping ? ERROR_SUCCESS : GetLastError();
        CloseHandle(file);
        if (!mapping)
            return Result<void>::Err(NativeError("Cannot size Lightmap scratch", mapError));
        data_ = static_cast<std::byte*>(MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, size));
        const auto viewError = data_ ? ERROR_SUCCESS : GetLastError();
        CloseHandle(mapping);
        if (!data_)
            return Result<void>::Err(NativeError("Cannot map Lightmap scratch", viewError));
#else
        const int file = open(path.c_str(), O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (file < 0)
            return Result<void>::Err(NativeError("Cannot create Lightmap scratch", errno));
        path_ = path;
        const int allocation = posix_fallocate(file, 0, static_cast<off_t>(bytes));
        if (allocation != 0) {
            close(file);
            return Result<void>::Err(NativeError("Cannot size Lightmap scratch", allocation));
        }
        auto* view = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, file, 0);
        const int viewError = view == MAP_FAILED ? errno : 0;
        close(file);
        if (viewError != 0)
            return Result<void>::Err(NativeError("Cannot map Lightmap scratch", viewError));
        data_ = static_cast<std::byte*>(view);
#endif
        size_ = size;
        return Result<void>::Ok();
    }

    auto At(std::uint64_t offset) const noexcept -> std::byte* { return data_ + offset; }

    auto Pixels(std::size_t headerBytes) const noexcept -> std::span<const std::byte> {
        return {data_ + headerBytes, size_ - headerBytes};
    }

  private:
    static auto NativeError(const char* message, int code) -> Error {
        return IoError(std::string{message} + ": " + std::system_category().message(code));
    }
    void Close() noexcept {
        if (data_) {
#if defined(_WIN32)
            UnmapViewOfFile(data_);
#else
            munmap(data_, size_);
#endif
        }
        if (path_.empty())
            return;
        std::error_code error;
        std::filesystem::remove(path_, error);
        if (error)
            DUCT_LOG_WARN(log::Category{"LightingBake"}, "Cannot remove lightmap scratch: %s",
                          error.message().c_str());
    }

    std::filesystem::path path_;
    std::byte* data_ = nullptr;
    std::size_t size_ = 0;
};

auto CheckCancelled(const std::atomic_bool& cancelled) -> Result<void> {
    if (cancelled.load(std::memory_order_relaxed))
        return Result<void>::Err(ErrorCode::OperationCancelled, "Lightmap stream cancelled",
                                 ErrorSubsystem::Rendering);
    return Result<void>::Ok();
}

auto Remaining(const rhi::GpuMemoryBudgetSnapshot& budget, rhi::GpuMemoryDomain domain)
    -> std::optional<std::uint64_t> {
    std::optional<std::uint64_t> maxFree;
    for (const auto& heap : budget.heaps) {
        if (heap.domain == domain && heap.budgetSupported)
            maxFree = std::max(maxFree.value_or(0),
                               heap.budgetBytes - std::min(heap.budgetBytes, heap.usageBytes));
    }
    return maxFree;
}

auto PhaseExtent(std::uint32_t edge, std::uint32_t origin, std::uint32_t core) -> std::uint32_t {
    return std::min(edge - origin, core);
}

} // namespace

struct LightmapBakeStream::Impl {
    struct Cursor {
        std::uint32_t receiver = 0, x = 0, y = 0;
    };
    struct RasterWork {
        LightmapRasterRect rect;
        std::optional<Result<LightmapRasterBlock>> block;
        double ns = 0.0;
    };
    PackedLightmapScene input;
    jobs::JobSystem& jobs;
    const std::uint32_t core;
    std::shared_ptr<AtlasScratchMapping> file;
    resource::LightmapResourceDesc output;
    std::unique_ptr<render_runtime::LightmapBakeGpuProcessor> processor;
    std::optional<resource::LightmapResourceDesc> completed;
    std::atomic_bool cancelled = false;
    std::uint64_t prefixBytes = 0, totalBlocks = 0, completedBlocks = 0, emptyBlocks = 0;
    std::uint64_t coveredTexels = 0;
    std::uint32_t receiver = 0, cx = 0, cy = 0;
    bool inFlight = false, warned = false, coveredReceiver = false;
    jobs::JobCounter pendingRaster;
    std::optional<RasterWork> raster;
    double rasterNs = 0.0, writeNs = 0.0;
    std::uint64_t haloValid = 0;

    Impl(PackedLightmapScene source, jobs::JobSystem& jobSystem, std::uint32_t coreEdge)
        : input(std::move(source)), jobs(jobSystem), core(coreEdge) {}

    ~Impl() {
        cancelled.store(true, std::memory_order_relaxed);
        if (!pendingRaster.IsNull()) {
            auto joined = jobs.Wait(pendingRaster);
            if (joined.IsErr())
                Fatal("LightmapRaster", joined.GetError());
        }
    }

    auto Next() const -> Cursor {
        const auto edge = input.receivers[receiver].size;
        const auto x = cx + PhaseExtent(edge, cx, core);
        if (x < edge)
            return {receiver, x, cy};
        const auto y = cy + PhaseExtent(edge, cy, core);
        return y < edge ? Cursor{receiver, 0, y} : Cursor{receiver + 1, 0, 0};
    }

    auto Schedule(Cursor next) -> Result<void> {
        if (next.receiver >= input.receivers.size())
            return Result<void>::Ok();
        const auto size = input.receivers[next.receiver].size;
        const auto wx = next.x - std::min(next.x, kLightmapWorkHalo);
        const auto wy = next.y - std::min(next.y, kLightmapWorkHalo);
        const auto ex = next.x + PhaseExtent(size, next.x, core);
        const auto ey = next.y + PhaseExtent(size, next.y, core);
        raster.emplace(RasterWork{.rect = {wx, wy, ex + std::min(kLightmapWorkHalo, size - ex) - wx,
                                           ey + std::min(kLightmapWorkHalo, size - ey) - wy}});
        DUCT_TRY_ASSIGN(pendingRaster,
                        jobs.Submit({.body =
                                         [this, index = next.receiver](jobs::JobContext&) {
                                             const auto started = Clock::now();
                                             raster->block.emplace(input.rasters[index].Rasterize(
                                                 raster->rect, cancelled));
                                             raster->ns = std::chrono::duration<double, std::nano>(
                                                              Clock::now() - started)
                                                              .count();
                                         },
                                     .debugName = "Editor.RasterLightmapBlock"}));
        return Result<void>::Ok();
    }

    auto ByteOffset(std::uint32_t page, std::uint32_t plane, std::uint32_t x, std::uint32_t y) const
        -> std::uint64_t {
        return prefixBytes +
               kPixelBytes * (((2ULL * page + plane) * input.height + y) * input.width + x);
    }

    auto WriteCore(std::span<const std::byte> pixels) -> Result<void> {
        const auto& r = input.receivers[receiver];
        const auto width = PhaseExtent(r.size, cx, core), height = PhaseExtent(r.size, cy, core);
        const auto row = width * kPixelBytes;
        const auto one = row * height;
        const bool tiled = r.surface.tilesX > 1 || r.surface.tilesY > 1;
        const auto interior = input.width - 2;
        for (std::uint32_t plane = 0; plane < 2; ++plane) {
            for (std::uint32_t y = 0; y < height; ++y) {
                DUCT_TRY(CheckCancelled(cancelled));
                const auto* bytes = pixels.data() + plane * one + y * row;
                if (!tiled) {
                    std::memcpy(
                        file->At(ByteOffset(r.surface.pageIndex, plane, r.x + cx, r.y + cy + y)),
                        bytes, row);
                    continue;
                }
                const auto gy = cy + y;
                for (std::uint32_t x = 0; x < width;) {
                    const auto gx = cx + x;
                    const auto page =
                        r.surface.pageIndex + (gy / interior) * r.surface.tilesX + gx / interior;
                    const auto localX = gx % interior;
                    const auto count = std::min(width - x, interior - localX);
                    std::memcpy(file->At(ByteOffset(page, plane, localX + 1, gy % interior + 1)),
                                bytes + x * kPixelBytes, count * kPixelBytes);
                    x += count;
                }
            }
        }
        return Result<void>::Ok();
    }

    auto FillGuards(const PackedLightmapReceiver& r) -> Result<void> {
        const auto& grid = r.surface;
        if (grid.tilesX == 1 && grid.tilesY == 1)
            return Result<void>::Ok();
        const auto edge = input.width, interior = edge - 2;
        const auto virtualW = grid.tilesX * interior, virtualH = grid.tilesY * interior;
        const auto src = [&](std::uint32_t plane, std::uint32_t x, std::uint32_t y) {
            return ByteOffset(grid.pageIndex + (y / interior) * grid.tilesX + x / interior, plane,
                              x % interior + 1, y % interior + 1);
        };
        for (std::uint32_t plane = 0; plane < 2; ++plane)
            for (std::uint32_t ty = 0; ty < grid.tilesY; ++ty)
                for (std::uint32_t tx = 0; tx < grid.tilesX; ++tx) {
                    DUCT_TRY(CheckCancelled(cancelled));
                    const auto page = grid.pageIndex + ty * grid.tilesX + tx;
                    const auto x = tx * interior, y = ty * interior;
                    const auto above = y == 0 ? 0 : y - 1;
                    const auto below = std::min(virtualH - 1, y + interior);
                    const auto left = x == 0 ? 0 : x - 1;
                    const auto right = std::min(virtualW - 1, x + interior);
                    for (const bool last : {false, true}) {
                        const auto gy = last ? below : above;
                        std::memcpy(file->At(ByteOffset(page, plane, 1, last ? edge - 1 : 0)),
                                    file->At(src(plane, x, gy)), interior * kPixelBytes);
                    }
                    for (std::uint32_t iy = 0; iy < edge; ++iy) {
                        const auto gy = iy == 0 ? above : iy == edge - 1 ? below : y + iy - 1;
                        // Include the corners: both axes independently cross to the neighbor
                        // interior; no read ever depends on a previously written guard.
                        std::memcpy(file->At(ByteOffset(page, plane, 0, iy)),
                                    file->At(src(plane, left, gy)), kPixelBytes);
                        std::memcpy(file->At(ByteOffset(page, plane, edge - 1, iy)),
                                    file->At(src(plane, right, gy)), kPixelBytes);
                    }
                }
        return Result<void>::Ok();
    }

    auto Advance() -> Result<void> {
        ++completedBlocks;
        const auto& r = input.receivers[receiver];
        const auto next = Next();
        if (next.receiver != receiver) {
            if (!coveredReceiver)
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "No sampleable UV1 texels in lightmap receiver " +
                                             core::FormatGuid(r.entity.ToGuid()),
                                         ErrorSubsystem::Rendering);
            DUCT_TRY(FillGuards(r));
            warned = false;
            coveredReceiver = false;
        }
        receiver = next.receiver;
        cx = next.x;
        cy = next.y;
        return Result<void>::Ok();
    }
};

LightmapBakeStream::LightmapBakeStream(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
LightmapBakeStream::~LightmapBakeStream() = default;

auto LightmapBakeStream::ChooseCore(const rhi::Device& device, const PackedLightmapScene& input)
    -> Result<std::uint32_t> {
    const auto& limits = device.GetFeatureProfile().limits;
    DUCT_TRY_ASSIGN(const auto atlasBytes,
                    render_residency::LightmapAtlasBytes(device, input.width, input.height,
                                                         input.pageCount, input.receivers.size()));
    const auto budget = device.CaptureMemoryBudget();
    const auto available = Remaining(budget, rhi::GpuMemoryDomain::DeviceLocal);
    const auto system = Remaining(budget, rhi::GpuMemoryDomain::BackendPrivate);
    // Both backends report CPU-visible transfers on their system heap when there is one.
    // A single reported heap is shared; count its allocation only once.
    const bool shared = budget.heaps.size() == 1 || system == 0;
    constexpr auto uploadBandBytes = 8ULL * 1024 * 1024;
    const auto largest = std::ranges::max(input.receivers, {}, &PackedLightmapReceiver::size).size;
    for (std::uint32_t size = std::min(1344U, std::max(16U, largest)); size >= 16;
         size = size == 16 ? 0 : std::max(16U, size / 2)) {
        auto work = render_runtime::LightmapBakeGpuProcessor::RequiredWorkspace(
            device, size + 2 * kLightmapWorkHalo, size);
        if (work.IsErr()) {
            if (work.GetError().Code() != ErrorCode::InvalidData)
                return Result<std::uint32_t>::Err(std::move(work).TakeError());
            continue;
        }
        const auto transfer = work.Unwrap().transfer + uploadBandBytes;
        const auto local = work.Unwrap().deviceLocal + (shared ? transfer : 0ULL);
        if ((!available || (atlasBytes <= *available && local <= *available - atlasBytes)) &&
            (shared || !system || transfer <= *system))
            return Result<std::uint32_t>::Ok(size);
    }
    return Result<std::uint32_t>::Err(
        ErrorCode::OutOfGPUMemory,
        std::format("Lightmap receiver {} needs {} pages / {} layers and {} atlas bytes; "
                    "workspace could not fit, device storage range {}, available local/system "
                    "bytes {}/{}",
                    core::FormatGuid(input.receivers.back().entity.ToGuid()), input.pageCount,
                    2ULL * input.pageCount, atlasBytes, limits.maxStorageBufferRange,
                    available ? std::to_string(*available) : "unknown",
                    shared   ? "shared"
                    : system ? std::to_string(*system)
                             : "unknown"),
        ErrorSubsystem::Rendering);
}

auto LightmapBakeStream::Create(PackedLightmapScene input, jobs::JobSystem& jobs,
                                render_runtime::RayBakeGpuScene& scene,
                                const shader::Package& package, std::uint32_t pairs,
                                std::uint32_t core, core::AssetId sceneId, std::string revision)
    -> Result<std::unique_ptr<LightmapBakeStream>> {
    using R = Result<std::unique_ptr<LightmapBakeStream>>;
    auto impl = std::make_unique<Impl>(std::move(input), jobs, core);
    auto& p = *impl;
    const auto& packed = p.input;
    resource::LightmapResourceDesc desc{.sourceScene = sceneId,
                                        .pageWidth = packed.width,
                                        .pageHeight = packed.height,
                                        .pageCount = packed.pageCount,
                                        .inputRevision = std::move(revision),
                                        .dependencies = packed.dependencies};
    for (const auto& r : packed.receivers) {
        desc.surfaces.push_back({.entity = r.entity,
                                 .mesh = r.surface.mesh,
                                 .artifact = r.surface.artifact,
                                 .uvScaleBias = r.surface.uvScaleBias,
                                 .pageIndex = r.surface.pageIndex,
                                 .tilesX = r.surface.tilesX,
                                 .tilesY = r.surface.tilesY});
        const auto axis = 1ULL + (r.size - 1) / core;
        p.totalBlocks += axis * axis;
    }
    DUCT_TRY_ASSIGN(const auto header, resource::EncodeLightmapHeader(desc));
    DUCT_TRY_ASSIGN(const auto payload,
                    resource::LightmapPixelBytes(packed.width, packed.height, packed.pageCount));
    if (payload > std::numeric_limits<std::uint64_t>::max() - header.size())
        return R::Err(IoError("Staged Lightmap file offsets exceed platform limits"));
    std::error_code error;
    auto folder = std::filesystem::temp_directory_path(error);
    if (error)
        return R::Err(IoError("Cannot resolve Lightmap scratch directory: " + error.message()));
    p.file = std::make_shared<AtlasScratchMapping>();
    const auto path =
        folder / ("duct-lightmap-" + core::FormatGuid(core::GenerateGuidV4()) + ".ductlightmap");
    DUCT_TRY(p.file->Create(path, header.size() + payload));
    p.output = std::move(desc);
    p.prefixBytes = header.size();
    std::memcpy(p.file->At(0), header.data(), header.size());
    DUCT_TRY_ASSIGN(p.processor, render_runtime::LightmapBakeGpuProcessor::Create(
                                     scene, package, core + 2 * kLightmapWorkHalo, pairs, core));
    DUCT_TRY(p.Schedule({}));
    return R::Ok(std::unique_ptr<LightmapBakeStream>(new LightmapBakeStream(std::move(impl))));
}

auto LightmapBakeStream::Poll() -> Result<void> {
    auto& p = *impl_;
    DUCT_TRY(p.processor->Poll());
    if (p.cancelled || p.completed)
        return Result<void>::Ok();
    if (p.inFlight) {
        if (!p.processor->IsComplete())
            return Result<void>::Ok();
        const auto started = Clock::now();
        DUCT_TRY(p.WriteCore(p.processor->CorePixels()));
        p.inFlight = false;
        DUCT_TRY(p.Advance());
        p.writeNs += std::chrono::duration<double, std::nano>(Clock::now() - started).count();
    }
    const auto until = Clock::now() + std::chrono::milliseconds(3);
    while (p.receiver < p.input.receivers.size() && Clock::now() < until) {
        const auto& r = p.input.receivers[p.receiver];
        const auto x = p.cx, y = p.cy;
        const auto w = PhaseExtent(r.size, x, p.core), h = PhaseExtent(r.size, y, p.core);
        if (!p.jobs.IsComplete(p.pendingRaster))
            return Result<void>::Ok();
        DUCT_TRY(p.jobs.Wait(std::exchange(p.pendingRaster, {})));
        const auto [wx, wy, ww, wh] = p.raster->rect;
        p.rasterNs += p.raster->ns;
        auto result = std::move(*p.raster->block);
        p.raster.reset();
        DUCT_TRY_ASSIGN(const auto block, std::move(result));
        p.haloValid += block.covered;
        if (block.guardOverlap && !p.warned) {
            DUCT_LOG_WARN(log::Category{"LightingBake"}, "Lightmap chart guards overlap on %s",
                          core::FormatGuid(r.entity.ToGuid()).c_str());
            p.warned = true;
        }
        if (block.covered == 0) {
            ++p.emptyBlocks;
            DUCT_TRY(p.Advance());
            DUCT_TRY(p.Schedule({p.receiver, p.cx, p.cy}));
            continue;
        }
        p.coveredReceiver = true;
        for (std::uint32_t row = 0; row < h; ++row) {
            for (std::uint32_t col = 0; col < w; ++col)
                p.coveredTexels +=
                    block.texels[(y - wy + row) * std::uint64_t{ww} + x - wx + col].sample[1] != 0;
        }
        const auto fold = [](std::uint64_t word) {
            return static_cast<std::uint32_t>(word) ^ static_cast<std::uint32_t>(word >> 32);
        };
        DUCT_TRY(p.processor->BeginBlock({.receiver = p.receiver,
                                          .seedLo = fold(r.entity.lo),
                                          .seedHi = fold(r.entity.hi),
                                          .receiverW = r.size,
                                          .receiverH = r.size,
                                          .originX = wx,
                                          .originY = wy,
                                          .width = ww,
                                          .height = wh,
                                          .coreX = x - wx,
                                          .coreY = y - wy,
                                          .coreW = w,
                                          .coreH = h},
                                         std::as_bytes(std::span{block.texels})));
        p.inFlight = true;
        return p.Schedule(p.Next());
    }
    if (p.receiver == p.input.receivers.size()) {
        DUCT_TRY(CheckCancelled(p.cancelled));
        // Freeze the mapping. Residency and publication read the same immutable bytes.
        // The scratch file is disposable; the normal asset transaction owns durability.
        p.output.planes =
            resource::LightmapPlaneSource::FromView(p.file->Pixels(p.prefixBytes), p.file);
        DUCT_TRY(resource::ValidateLightmapLayout(p.output));
        p.completed = std::move(p.output);
        DUCT_LOG_INFO(log::Category{"LightingBake"},
                      "Lightmap stream: pages=%u, extent=%ux%u, active=%llu, work_valid=%llu, "
                      "blocks=%llu, skipped=%llu, core=%u, raster_ms=%.3f, write_ms=%.3f",
                      p.input.pageCount, p.input.width, p.input.height,
                      static_cast<unsigned long long>(p.coveredTexels),
                      static_cast<unsigned long long>(p.haloValid),
                      static_cast<unsigned long long>(p.totalBlocks),
                      static_cast<unsigned long long>(p.emptyBlocks), p.core, p.rasterNs / 1e6,
                      p.writeNs / 1e6);
    }
    return Result<void>::Ok();
}

auto LightmapBakeStream::Append(frame_graph::Graph& graph, rhi::FrameResourceContext frame)
    -> Result<void> {
    return impl_->processor->Append(graph, frame);
}
auto LightmapBakeStream::FinishFrame(std::optional<rhi::GpuRetirementToken> token) -> Result<void> {
    return impl_->processor->FinishFrame(token);
}
auto LightmapBakeStream::Shutdown() -> Result<void> {
    Cancel();
    if (!impl_->pendingRaster.IsNull())
        DUCT_TRY(impl_->jobs.Wait(std::exchange(impl_->pendingRaster, {})));
    return impl_->processor->Shutdown();
}
auto LightmapBakeStream::IsComplete() const noexcept -> bool {
    return impl_->cancelled
               ? (impl_->pendingRaster.IsNull() || impl_->jobs.IsComplete(impl_->pendingRaster)) &&
                     impl_->processor->IsComplete()
               : impl_->completed.has_value();
}
auto LightmapBakeStream::CompletedTiles() const noexcept -> std::uint32_t {
    return static_cast<std::uint32_t>(
        std::min<std::uint64_t>(impl_->completedBlocks, std::numeric_limits<std::uint32_t>::max()));
}
auto LightmapBakeStream::TotalTiles() const noexcept -> std::uint32_t {
    return static_cast<std::uint32_t>(
        std::min<std::uint64_t>(impl_->totalBlocks, std::numeric_limits<std::uint32_t>::max()));
}
auto LightmapBakeStream::Progress() const noexcept -> render_runtime::LightmapBakeGpuProgress {
    auto progress = impl_->processor->Progress();
    progress.percent = static_cast<std::uint32_t>(std::min(
        impl_->completed ? 100.0 : 99.0, 100.0 * static_cast<double>(impl_->completedBlocks) /
                                             static_cast<double>(impl_->totalBlocks)));
    return progress;
}
auto LightmapBakeStream::TakeResult() -> resource::LightmapResourceDesc {
    DUCT_ASSERT(impl_->completed && !impl_->cancelled, "Lightmap stream is not complete");
    return std::move(*impl_->completed);
}
auto LightmapBakeStream::TakeReceiverMeshes() -> ResourceLease {
    return std::move(impl_->input.receiverMeshes);
}
void LightmapBakeStream::Cancel() noexcept {
    impl_->cancelled.store(true, std::memory_order_relaxed);
    impl_->processor->Cancel();
}
void LightmapBakeStream::NotifyUntrackableSubmission() noexcept {
    impl_->cancelled.store(true, std::memory_order_relaxed);
    impl_->processor->NotifyUntrackableSubmission();
}

} // namespace duct::editor
