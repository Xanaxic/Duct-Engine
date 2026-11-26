#include "lightmap_bake_stream.h"

#include "editor_lightmap_scene.h"
#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/rendering/render_residency/lightmap_atlas_residency.h"
#include "engine/rendering/render_runtime/ray_bake_gpu_scene.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/resource/resource_types/lightmap_codec.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <limits>
#include <utility>

namespace duct::editor {
namespace {

constexpr std::uint64_t kPixelBytes = resource::kLightmapTexelBytes;
using Clock = std::chrono::steady_clock;

struct StagedAtlas {
    std::filesystem::path path;
    ~StagedAtlas() {
        std::error_code error;
        std::filesystem::remove(path, error);
        if (error)
            DUCT_LOG_WARN(log::Category{"LightingBake"}, "Cannot remove lightmap scratch: %s",
                          error.message().c_str());
    }
};

auto IoError(std::string message) -> Error {
    return {ErrorCode::FileCorrupted, std::move(message), ErrorSubsystem::IO};
}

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
    PackedLightmapScene input;
    const std::uint32_t core;
    std::shared_ptr<StagedAtlas> scratch;
    std::fstream file;
    std::unique_ptr<render_runtime::LightmapBakeGpuProcessor> processor;
    std::optional<resource::LightmapResourceDesc> completed;
    std::atomic_bool cancelled = false;
    std::uint64_t prefixBytes = 0, totalBlocks = 0, completedBlocks = 0, emptyBlocks = 0;
    std::uint64_t coveredTexels = 0;
    std::uint32_t receiver = 0, cx = 0, cy = 0;
    bool inFlight = false, warned = false, coveredReceiver = false;

    Impl(PackedLightmapScene source, std::uint32_t coreEdge)
        : input(std::move(source)), core(coreEdge) {}

    auto ByteOffset(std::uint32_t page, std::uint32_t plane, std::uint32_t x, std::uint32_t y) const
        -> std::uint64_t {
        return prefixBytes +
               kPixelBytes * (((2ULL * page + plane) * input.height + y) * input.width + x);
    }

    auto Write(std::uint64_t offset, std::span<const std::byte> bytes) -> Result<void> {
        DUCT_TRY(CheckCancelled(cancelled));
        if (!file.seekp(static_cast<std::streamoff>(offset)) ||
            !file.write(reinterpret_cast<const char*>(bytes.data()),
                        static_cast<std::streamsize>(bytes.size())))
            return Result<void>::Err(IoError("Cannot write staged Lightmap block"));
        return Result<void>::Ok();
    }

    auto Read(std::uint64_t offset, std::span<std::byte> bytes) -> Result<void> {
        if (!file.seekg(static_cast<std::streamoff>(offset)) ||
            !file.read(reinterpret_cast<char*>(bytes.data()),
                       static_cast<std::streamsize>(bytes.size())))
            return Result<void>::Err(IoError("Cannot read staged Lightmap page edge"));
        return Result<void>::Ok();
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
                const auto bytes = pixels.subspan(plane * one + y * row, row);
                if (!tiled) {
                    DUCT_TRY(Write(ByteOffset(r.surface.pageIndex, plane, r.x + cx, r.y + cy + y),
                                   bytes));
                    continue;
                }
                const auto gy = cy + y;
                for (std::uint32_t x = 0; x < width;) {
                    const auto gx = cx + x;
                    const auto page =
                        r.surface.pageIndex + (gy / interior) * r.surface.tilesX + gx / interior;
                    const auto localX = gx % interior;
                    const auto count = std::min(width - x, interior - localX);
                    DUCT_TRY(Write(ByteOffset(page, plane, localX + 1, gy % interior + 1),
                                   bytes.subspan(x * kPixelBytes, count * kPixelBytes)));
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
        std::vector<std::byte> row(interior * kPixelBytes);
        std::array<std::byte, kPixelBytes> pixel{};
        const auto src = [&](std::uint32_t plane, std::uint32_t x, std::uint32_t y) {
            return ByteOffset(grid.pageIndex + (y / interior) * grid.tilesX + x / interior, plane,
                              x % interior + 1, y % interior + 1);
        };
        for (std::uint32_t plane = 0; plane < 2; ++plane)
            for (std::uint32_t ty = 0; ty < grid.tilesY; ++ty)
                for (std::uint32_t tx = 0; tx < grid.tilesX; ++tx) {
                    const auto page = grid.pageIndex + ty * grid.tilesX + tx;
                    const auto x = tx * interior, y = ty * interior;
                    const auto above = y == 0 ? 0 : y - 1;
                    const auto below = std::min(virtualH - 1, y + interior);
                    const auto left = x == 0 ? 0 : x - 1;
                    const auto right = std::min(virtualW - 1, x + interior);
                    for (const bool last : {false, true}) {
                        const auto gy = last ? below : above;
                        DUCT_TRY(Read(src(plane, x, gy), row));
                        DUCT_TRY(Write(ByteOffset(page, plane, 1, last ? edge - 1 : 0), row));
                    }
                    for (std::uint32_t iy = 0; iy < edge; ++iy) {
                        const auto gy = iy == 0 ? above : iy == edge - 1 ? below : y + iy - 1;
                        // Include the corners: both axes independently cross to the neighbor
                        // interior; no read ever depends on a previously written guard.
                        DUCT_TRY(Read(src(plane, left, gy), pixel));
                        DUCT_TRY(Write(ByteOffset(page, plane, 0, iy), pixel));
                        DUCT_TRY(Read(src(plane, right, gy), pixel));
                        DUCT_TRY(Write(ByteOffset(page, plane, edge - 1, iy), pixel));
                    }
                }
        return Result<void>::Ok();
    }

    auto Advance() -> Result<void> {
        ++completedBlocks;
        const auto& r = input.receivers[receiver];
        cx += PhaseExtent(r.size, cx, core);
        if (cx == r.size) {
            cx = 0;
            cy += PhaseExtent(r.size, cy, core);
        }
        if (cy == r.size) {
            if (!coveredReceiver)
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "No sampleable UV1 texels in lightmap receiver " +
                                             core::FormatGuid(r.entity.ToGuid()),
                                         ErrorSubsystem::Rendering);
            DUCT_TRY(FillGuards(r));
            ++receiver;
            cy = 0;
            warned = false;
            coveredReceiver = false;
        }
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
    for (std::uint32_t size = std::min(480U, std::max(16U, largest)); size >= 16;
         size = size == 16 ? 0 : std::max(16U, size / 2)) {
        auto work = render_runtime::LightmapBakeGpuProcessor::RequiredWorkspace(
            device, size + 2 * kLightmapWorkHalo);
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

auto LightmapBakeStream::Create(PackedLightmapScene input, render_runtime::RayBakeGpuScene& scene,
                                const shader::Package& package, std::uint32_t pairs,
                                std::uint32_t core, core::AssetId sceneId, std::string revision)
    -> Result<std::unique_ptr<LightmapBakeStream>> {
    using R = Result<std::unique_ptr<LightmapBakeStream>>;
    auto impl = std::make_unique<Impl>(std::move(input), core);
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
    if (payload > std::uint64_t{std::numeric_limits<std::streamoff>::max()} - header.size())
        return R::Err(IoError("Staged Lightmap file offsets exceed platform limits"));
    std::error_code error;
    auto folder = std::filesystem::temp_directory_path(error);
    if (error)
        return R::Err(IoError("Cannot resolve Lightmap scratch directory: " + error.message()));
    p.scratch = std::make_shared<StagedAtlas>();
    p.scratch->path =
        folder / ("duct-lightmap-" + core::FormatGuid(core::GenerateGuidV4()) + ".ductlightmap");
    p.file.open(p.scratch->path, std::ios::binary | std::ios::in | std::ios::out | std::ios::trunc);
    if (!p.file)
        return R::Err(IoError("Cannot open Lightmap scratch file"));
    p.prefixBytes = header.size();
    DUCT_TRY(p.Write(0, header));
    // Extending a new regular file exposes zero-filled bytes; unwritten work blocks require no IO.
    p.file.close();
    if (!p.file)
        return R::Err(IoError("Cannot flush Lightmap scratch header"));
    std::filesystem::resize_file(p.scratch->path, header.size() + payload, error);
    if (error)
        return R::Err(IoError("Cannot size Lightmap scratch file: " + error.message()));
    p.file.open(p.scratch->path, std::ios::binary | std::ios::in | std::ios::out);
    if (!p.file)
        return R::Err(IoError("Cannot reopen sized Lightmap scratch file"));
    DUCT_TRY_ASSIGN(p.processor, render_runtime::LightmapBakeGpuProcessor::Create(
                                     scene, package, core + 2 * kLightmapWorkHalo, pairs));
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
        DUCT_TRY(p.WriteCore(p.processor->CorePixels()));
        p.inFlight = false;
        DUCT_TRY(p.Advance());
    }
    const auto until = Clock::now() + std::chrono::milliseconds(3);
    while (p.receiver < p.input.receivers.size() && Clock::now() < until) {
        const auto& r = p.input.receivers[p.receiver];
        const auto x = p.cx, y = p.cy;
        const auto w = PhaseExtent(r.size, x, p.core), h = PhaseExtent(r.size, y, p.core);
        const auto start = [](std::uint32_t value) {
            return value > kLightmapWorkHalo ? value - kLightmapWorkHalo : 0;
        };
        const auto wx = start(x), wy = start(y);
        const auto ww = x + w + std::min(kLightmapWorkHalo, r.size - x - w) - wx;
        const auto wh = y + h + std::min(kLightmapWorkHalo, r.size - y - h) - wy;
        DUCT_TRY_ASSIGN(const auto block,
                        p.input.rasters[p.receiver].Rasterize({wx, wy, ww, wh}, p.cancelled));
        if (block.guardOverlap && !p.warned) {
            DUCT_LOG_WARN(log::Category{"LightingBake"}, "Lightmap chart guards overlap on %s",
                          core::FormatGuid(r.entity.ToGuid()).c_str());
            p.warned = true;
        }
        if (block.covered == 0) {
            ++p.emptyBlocks;
            DUCT_TRY(p.Advance());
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
        return Result<void>::Ok();
    }
    if (p.receiver == p.input.receivers.size()) {
        DUCT_TRY(CheckCancelled(p.cancelled));
        p.file.close();
        if (!p.file)
            return Result<void>::Err(IoError("Cannot flush completed DLM0 atlas"));
        DUCT_TRY_ASSIGN(const auto result, resource::OpenLightmapFile(p.scratch->path, p.scratch));
        p.completed = result.GetDesc();
        DUCT_LOG_INFO(
            log::Category{"LightingBake"},
            "Lightmap stream: pages=%u, extent=%ux%u, active=%llu, blocks=%llu, skipped=%llu",
            p.input.pageCount, p.input.width, p.input.height,
            static_cast<unsigned long long>(p.coveredTexels),
            static_cast<unsigned long long>(p.totalBlocks),
            static_cast<unsigned long long>(p.emptyBlocks));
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
    return impl_->processor->Shutdown();
}
auto LightmapBakeStream::IsComplete() const noexcept -> bool {
    return impl_->cancelled ? impl_->processor->IsComplete() : impl_->completed.has_value();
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
