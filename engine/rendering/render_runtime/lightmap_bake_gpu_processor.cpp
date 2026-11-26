#include "lightmap_bake_gpu_processor.h"

#include "ray_bake_gpu_scene.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "shaders/common/lightmap_bake_constants.inc"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <format>
#include <limits>
#include <numeric>
#include <utility>

namespace duct::render_runtime {
namespace {
namespace fg = frame_graph;
using namespace rhi;

constexpr std::uint64_t kWordBytes = 16;
constexpr std::uint64_t kItemBytes = 64;
constexpr std::uint64_t kItemValidOffset = 3 * kWordBytes + sizeof(std::uint32_t);
constexpr std::uint32_t kPostSteps = 5;
constexpr std::uint32_t kTraceTile = 64;
constexpr double kTraceBudgetNs = 30.0e6;
// Empty tiles can predict a near-zero cost before the next dense region. Bound the burst too.
constexpr std::uint32_t kMaxTraceTilesPerFrame = 64;
constexpr auto kStorageUsage =
    BufferUsage::Storage | BufferUsage::TransferDst | BufferUsage::TransferSrc;

auto Invalid(const char* message) -> Error {
    return {ErrorCode::InvalidData, message, ErrorSubsystem::Rendering};
}

constexpr auto Align(std::uint64_t n, std::uint64_t alignment) noexcept -> std::uint64_t {
    return (n + alignment - 1) / alignment * alignment;
}

struct TileLayout {
    std::uint32_t pitch, upper, lower;
    std::uint64_t bytes;
};

auto Layout(std::uint32_t size, const DeviceLimits& limits) -> Result<TileLayout> {
    const auto pitch =
        Align(8ULL * size, std::lcm(16ULL, std::max(limits.bufferCopyRowPitchAlignment,
                                                    limits.textureUploadRowPitchAlignment)));
    const auto align = std::lcm(
        16ULL, std::max(limits.bufferCopyOffsetAlignment, limits.textureUploadOffsetAlignment));
    const auto upper = Align(10ULL * size * size * kWordBytes, align);
    const auto lower = Align(upper + pitch * size, align);
    const auto bytes = lower + pitch * size;
    if (bytes / kWordBytes > std::numeric_limits<std::uint32_t>::max())
        return Result<TileLayout>::Err(Invalid("Lightmap work offsets exceed uint4 indexing"));
    return Result<TileLayout>::Ok({static_cast<std::uint32_t>(pitch),
                                   static_cast<std::uint32_t>(upper / kWordBytes),
                                   static_cast<std::uint32_t>(lower / kWordBytes), bytes});
}
} // namespace

struct LightmapBakeGpuProcessor::Impl {
    Impl(gpu_runtime::Runtime& owner, RayBakeGpuScene& scene)
        : gpu(owner), device(owner.GetDevice()), rayScene(scene) {}

    gpu_runtime::Runtime& gpu;
    Device& device;
    RayBakeGpuScene& rayScene;
    BufferHandle work{}, staging{}, readback{};
    BindGroupLayoutHandle groupLayout{};
    BindGroupHandle group{};
    ShaderHandle shader{};
    PipelineHandle layout{}, pipeline{};
    TimestampQueryPoolHandle timer{};
    std::optional<GpuRetirementToken> lastUse;
    FrameResourceContext frame{};
    gpu_runtime::ReadbackTicket ticket{};
    std::optional<Error> readbackError;
    std::vector<LightmapBakeTile> tiles;
    std::vector<std::vector<std::uint32_t>> occupied;
    std::uint64_t completedWork = 0, totalWork = 0;
    std::uint32_t skippedTraceTiles = 0, totalTraceTiles = 0, submittedFrames = 0;
    bool receiverUploaded = false;
    std::vector<std::byte> items, rows, pixels;
    std::uint64_t workBytes = 0, readbackBytes = 0;
    std::uint32_t width = 0, height = 0, pairs = 0, pairBudget = 1;
    std::uint32_t receiver = 0, traceTile = 0, start = 0;
    std::uint32_t pass = 0; // 0=trace, 1..3=filter, 4=encode, 5=pack/readback
    std::uint32_t batch = 0, submittedTraceTiles = 0;
    double traceTileNs = 0.0;
    double traceNs = 0.0, denoiseExportNs = 0.0;
    std::chrono::steady_clock::time_point recordedAt;
    TileLayout tileLayout{};
    ResourceState workState = ResourceState::Common;
    bool recorded = false, pending = false, cancelled = false, untrackable = false;
    bool building = false;

    auto Initialize(const shader::Package& package, std::uint32_t maxSize) -> Result<void> {
        const auto& limits = device.GetFeatureProfile().limits;
        DUCT_TRY_ASSIGN(const auto maximum, Layout(maxSize, limits));
        workBytes = maximum.bytes;
        readbackBytes = 2ULL * maximum.pitch * maxSize;
        if (workBytes > limits.maxStorageBufferRange)
            return Result<void>::Err(
                Invalid("Lightmap receiver work exceeds storage-buffer range"));

        DUCT_TRY(shader::ValidatePackageForBackend(package, device.GetBackend()));
        DUCT_TRY_ASSIGN(shader, device.CreateShaderModule({.format = package.bytecode.format,
                                                           .stage = ShaderStage::Compute,
                                                           .bytecode = package.bytecode.bytes,
                                                           .entryPoint = "main",
                                                           .debugName = "lightmap_bake"}));
        const auto tlas = rayScene.HardwareTlas();
        if (tlas.IsValid() != package.featureSet.inlineRayQuery)
            return Result<void>::Err(Invalid("Lightmap shader does not match the ray bake scene"));
        const std::array entries{BindGroupLayoutEntry{.binding = 0,
                                                      .type = BindingType::StorageBuffer,
                                                      .stages = ShaderStageMask::Compute},
                                 BindGroupLayoutEntry{.binding = 1,
                                                      .type = BindingType::StorageBuffer,
                                                      .stages = ShaderStageMask::Compute},
                                 BindGroupLayoutEntry{.binding = 3,
                                                      .type = BindingType::ReadOnlyStorageBuffer,
                                                      .stages = ShaderStageMask::Compute},
                                 BindGroupLayoutEntry{.binding = 2,
                                                      .type = BindingType::AccelerationStructure,
                                                      .stages = ShaderStageMask::Compute}};
        const std::size_t entryCount = tlas.IsValid() ? 4 : 3;
        DUCT_TRY_ASSIGN(groupLayout, device.CreateBindGroupLayout(
                                         {.bindings = std::span{entries}.first(entryCount)}));
        const PushConstantRange push{.stages = ShaderStageMask::Compute,
                                     .size = DUCT_LM_PUSH_BYTES};
        DUCT_TRY_ASSIGN(layout,
                        device.CreatePipelineLayout({.bindGroupLayouts = std::span{&groupLayout, 1},
                                                     .pushConstantRanges = std::span{&push, 1}}));
        DUCT_TRY_ASSIGN(pipeline, device.CreateComputePipeline({.computeShader = shader,
                                                                .pipelineLayout = layout,
                                                                .debugName = "lightmap_bake"}));
        DUCT_TRY_ASSIGN(work, gpu.CreateBuffer({.size = workBytes,
                                                .usage = kStorageUsage,
                                                .debugName = "lightmap_receiver_work"}));
        DUCT_TRY_ASSIGN(group,
                        gpu.AllocateBindGroup({.layout = groupLayout,
                                               .kind = gpu_runtime::DescriptorKind::StorageBuffer,
                                               .debugName = "lightmap_bake"}));
        const std::array writes{
            BindGroupWrite{
                .bindGroup = group,
                .binding = 0,
                .type = BindingType::StorageBuffer,
                .buffer = {.buffer = rayScene.buffer_, .range = rayScene.bytes_, .stride = 16}},
            BindGroupWrite{.bindGroup = group,
                           .binding = 1,
                           .type = BindingType::StorageBuffer,
                           .buffer = {.buffer = work, .range = workBytes, .stride = 16}},
            BindGroupWrite{.bindGroup = group,
                           .binding = 3,
                           .type = BindingType::ReadOnlyStorageBuffer,
                           .buffer = {.buffer = rayScene.maskAlpha_,
                                      .range = rayScene.maskAlphaBytes_,
                                      .stride = 4}},
            BindGroupWrite{.bindGroup = group,
                           .binding = 2,
                           .type = BindingType::AccelerationStructure,
                           .accelerationStructure = tlas}};
        DUCT_TRY(gpu.UpdateBindGroup(std::span{writes}.first(entryCount)),
                 "Lightmap storage or ray query binding rejected by device");
        rows.resize(kItemBytes * maxSize * maxSize);
        DUCT_TRY_ASSIGN(staging, gpu.CreateBuffer({.size = rows.size(),
                                                   .usage = BufferUsage::TransferSrc,
                                                   .memoryUsage = MemoryUsage::CpuToGpu,
                                                   .debugName = "lightmap_receiver_rows"}));
        DUCT_TRY_ASSIGN(readback, gpu.CreateBuffer({.size = readbackBytes,
                                                    .usage = BufferUsage::TransferDst,
                                                    .memoryUsage = MemoryUsage::GpuToCpu,
                                                    .debugName = "lightmap_receiver_readback"}));
        if (limits.timestampQueries) {
            DUCT_TRY_ASSIGN(timer, device.CreateTimestampQueryPool(
                                       {.count = 2, .debugName = "lightmap_trace_batch"}));
        }
        return Result<void>::Ok();
    }

    void PlanTraceTiles() {
        occupied.resize(tiles.size());
        for (std::size_t i = 0; i < tiles.size(); ++i) {
            const auto tile = tiles[i];
            const auto side = std::min(tile.size, kTraceTile);
            const auto axis = tile.size / side;
            // Scan each atlas row once. The shader's Item() reads the same uint4 sample.y.
            std::vector<std::uint32_t> validTexels(axis * axis);
            for (std::uint32_t y = 0; y < tile.size; ++y) {
                const auto* row = items.data() + kItemBytes * ((tile.y + y) * width + tile.x);
                auto* counts = validTexels.data() + (y / side) * axis;
                for (std::uint32_t x = 0; x < tile.size; ++x) {
                    std::uint32_t valid;
                    std::memcpy(&valid, row + x * kItemBytes + kItemValidOffset, sizeof(valid));
                    counts[x / side] += valid != 0;
                }
            }
            auto& trace = occupied[i];
            trace.reserve(validTexels.size());
            for (std::uint32_t j = 0; j < validTexels.size(); ++j)
                if (validTexels[j] != 0)
                    trace.push_back(j);
            totalTraceTiles += axis * axis;
            skippedTraceTiles += axis * axis - static_cast<std::uint32_t>(trace.size());
            totalWork += trace.size() * static_cast<std::uint64_t>(pairs) + kPostSteps;
        }
    }

    auto UploadRows(fg::Builder& b, fg::ResourceHandle dst, const LightmapBakeTile& tile)
        -> Result<void> {
        const auto bytes = kItemBytes * tile.size;
        for (std::uint32_t row = 0; row < tile.size; ++row)
            std::memcpy(rows.data() + bytes * row,
                        items.data() + kItemBytes * ((tile.y + row) * width + tile.x), bytes);
        const auto count = bytes * tile.size;
        DUCT_TRY(device.WriteBuffer(staging, 0, std::span{rows}.first(count)));
        const auto src =
            b.ImportBuffer("Lightmap receiver upload", staging,
                           {.sizeBytes = rows.size(),
                            .usage = BufferUsage::TransferSrc,
                            .memoryUsage = MemoryUsage::CpuToGpu,
                            .initialState = ResourceState::CopySrc,
                            .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner});
        DUCT_TRY(b.BeginPass("Lightmap upload receiver", fg::PassType::Copy,
                             [this, count](fg::ExecuteContext& c) {
                                 return c.commandList.CopyBufferRegion(staging, 0, work, 0, count);
                             },
                             {.hasSideEffects = true}));
        DUCT_TRY(b.Read(src, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                        fg::FrameQueueIntent::Graphics));
        return b.Write(dst, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                       fg::FrameQueueIntent::Graphics);
    }

    auto Readback(fg::Builder& b, fg::ResourceHandle src, std::uint32_t size) -> Result<void> {
        const auto page = tileLayout.pitch * static_cast<std::uint64_t>(size);
        DUCT_TRY_ASSIGN(ticket, gpu.EnqueueReadback({.size = page * 2,
                                                     .debugName = "lightmap_receiver_readback",
                                                     .buffer = readback}));
        const auto dst =
            b.ImportBuffer("Lightmap receiver readback", readback,
                           {.sizeBytes = readbackBytes,
                            .usage = BufferUsage::TransferDst,
                            .memoryUsage = MemoryUsage::GpuToCpu,
                            .initialState = ResourceState::CopyDst,
                            .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner});
        DUCT_TRY(b.BeginPass("Lightmap readback receiver", fg::PassType::Copy,
                             [this, page](fg::ExecuteContext& c) -> Result<void> {
                                 DUCT_TRY(c.commandList.CopyBufferRegion(
                                     work, tileLayout.upper * kWordBytes, readback, 0, page));
                                 return c.commandList.CopyBufferRegion(
                                     work, tileLayout.lower * kWordBytes, readback, page, page);
                             },
                             {.hasSideEffects = true}));
        DUCT_TRY(b.Read(src, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                        fg::FrameQueueIntent::Graphics));
        return b.Write(dst, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                       fg::FrameQueueIntent::Graphics);
    }
};

LightmapBakeGpuProcessor::LightmapBakeGpuProcessor(gpu_runtime::Runtime& gpu,
                                                   RayBakeGpuScene& scene)
    : impl_(std::make_unique<Impl>(gpu, scene)) {}

LightmapBakeGpuProcessor::~LightmapBakeGpuProcessor() {
    auto result = Shutdown();
    if (result.IsErr())
        Fatal("LightmapBakeGpuProcessor", result.GetError());
}

auto LightmapBakeGpuProcessor::RequiredWorkBytes(const rhi::DeviceLimits& limits,
                                                 std::span<const LightmapBakeTile> tiles)
    -> Result<std::uint64_t> {
    if (tiles.empty())
        return Result<std::uint64_t>::Err(Invalid("Lightmap receiver list is empty"));
    const auto side = std::ranges::max(tiles, {}, &LightmapBakeTile::size).size;
    DUCT_TRY_ASSIGN(const auto layout, Layout(side, limits));
    if (layout.bytes > limits.maxStorageBufferRange)
        return Result<std::uint64_t>::Err(
            Invalid("Lightmap receiver work exceeds storage-buffer range"));
    return Result<std::uint64_t>::Ok(layout.bytes + kItemBytes * side * side +
                                     2ULL * layout.pitch * side);
}

auto LightmapBakeGpuProcessor::Create(RayBakeGpuScene& scene, const shader::Package& package,
                                      std::span<const std::byte> texels, std::uint32_t width,
                                      std::uint32_t height, std::span<const LightmapBakeTile> tiles,
                                      std::uint32_t pairs)
    -> Result<std::unique_ptr<LightmapBakeGpuProcessor>> {
    if (!scene.buffer_.IsValid() || tiles.empty() || tiles.size() > 64 || width == 0 ||
        height == 0 || width > 2048 || height > 2048 || pairs == 0 || pairs > 65535 ||
        texels.size() != kItemBytes * width * height)
        return Result<std::unique_ptr<LightmapBakeGpuProcessor>>::Err(
            Invalid("Invalid packed lightmap bake scene"));
    auto& gpu = scene.gpu_;
    const auto dimension = gpu.GetDevice().GetFeatureProfile().limits.maxTexture2DDimension;
    if (width > dimension || 2 * height > dimension)
        return Result<std::unique_ptr<LightmapBakeGpuProcessor>>::Err(
            Invalid("Lightmap atlas exceeds device texture dimensions"));
    std::uint32_t maximum = 0;
    for (const auto& tile : tiles) {
        if (!std::has_single_bit(tile.size) || tile.size < 32 || tile.size > 1024 ||
            tile.size > width || tile.size > height || tile.x > width - tile.size ||
            tile.y > height - tile.size)
            return Result<std::unique_ptr<LightmapBakeGpuProcessor>>::Err(
                Invalid("Invalid lightmap receiver rectangle"));
        maximum = std::max(maximum, tile.size);
    }
    auto owner =
        std::unique_ptr<LightmapBakeGpuProcessor>(new LightmapBakeGpuProcessor(gpu, scene));
    auto& p = *owner->impl_;
    DUCT_TRY(p.Initialize(package, maximum));
    p.width = width;
    p.height = height;
    p.pairs = pairs;
    p.tiles.assign(tiles.begin(), tiles.end());
    p.items.assign(texels.begin(), texels.end());
    p.PlanTraceTiles();
    p.pixels.resize(16ULL * width * height);
    return Result<std::unique_ptr<LightmapBakeGpuProcessor>>::Ok(std::move(owner));
}

auto LightmapBakeGpuProcessor::Append(fg::Graph& graph, FrameResourceContext frame)
    -> Result<void> {
    auto& p = *impl_;
    if (p.cancelled || p.readbackError || p.pending || p.recorded || p.receiver == p.tiles.size())
        return Result<void>::Ok();
    auto& b = graph.GetBuilder();
    DUCT_TRY_ASSIGN(p.building, p.rayScene.AppendHardwareBuild(b));
    if (p.building) {
        p.frame = frame;
        p.recorded = true;
        return Result<void>::Ok();
    }
    const auto tile = p.tiles[p.receiver];
    const auto n = tile.size * tile.size;
    DUCT_TRY_ASSIGN(p.tileLayout, Layout(tile.size, p.device.GetFeatureProfile().limits));
    DUCT_TRY_ASSIGN(const auto tlas, p.rayScene.ImportHardwareTrace(b));
    const auto scene = p.rayScene.Import(b);
    const auto alpha = p.rayScene.ImportMaskAlpha(b);
    const auto work =
        b.ImportBuffer("Lightmap receiver work", p.work,
                       {.sizeBytes = p.workBytes,
                        .usage = kStorageUsage,
                        .initialState = p.workState,
                        .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner});
    p.frame = frame;
    p.recorded = true;
    p.recordedAt = std::chrono::steady_clock::now();
    if (!p.receiverUploaded)
        DUCT_TRY(p.UploadRows(b, work, tile));
    const auto& occupied = p.occupied[p.receiver];
    if (p.pass == 0 && occupied.empty())
        p.pass = 1;
    constexpr std::array operations{DUCT_LM_TRACE_BATCH,      DUCT_LM_DENOISE_ATROUS,
                                    DUCT_LM_DENOISE_ATROUS,   DUCT_LM_DENOISE_ATROUS,
                                    DUCT_LM_ENCODE_DIRECTION, DUCT_LM_DILATE_AND_PACK};
    constexpr std::array steps{0U, 1U, 2U, 4U, 0U, 0U};
    const bool trace = p.pass == 0;
    const auto side = trace ? std::min(kTraceTile, tile.size) : tile.size;
    const auto tilesPerRow = tile.size / side;
    p.batch = trace ? std::min(p.pairBudget, p.pairs - p.start) : 0;
    p.submittedTraceTiles = 1;
    if (trace && p.start == 0 && p.batch == p.pairs && p.traceTileNs > 0) {
        const auto remaining = static_cast<std::uint32_t>(occupied.size()) - p.traceTile;
        p.submittedTraceTiles = static_cast<std::uint32_t>(
            std::clamp(kTraceBudgetNs / p.traceTileNs, 1.0,
                       static_cast<double>(std::min(remaining, kMaxTraceTilesPerFrame))));
    }
    const LightmapBakeParameters parameters{
        .control = DUCT_LM_CONTROL(operations[p.pass], tile.size, steps[p.pass]),
        .tileOrigin = 0,
        .tileExtent = DUCT_LM_PACK16(side, side),
        .pairRange = trace ? DUCT_LM_PACK16(p.start, p.batch) : 0,
        .pairsReceiver = DUCT_LM_PACK16(p.pairs, p.receiver),
        .items = 0,
        .accum = 4 * n,
        .ping = 6 * n,
        .pong = 8 * n,
        .rowPitchUints = p.tileLayout.pitch / 4,
        .upper = p.tileLayout.upper,
        .lower = p.tileLayout.lower};
    DUCT_TRY(b.BeginPass(
        "Lightmap ray bake", fg::PassType::Compute,
        [&p, trace, parameters, side, tilesPerRow](fg::ExecuteContext& c) -> Result<void> {
            auto& cmd = c.commandList;
            if (trace && p.timer.IsValid()) {
                DUCT_TRY(cmd.ResetTimestamps(p.timer, 0, 2));
                DUCT_TRY(cmd.WriteTimestamp(p.timer, 0));
            }
            DUCT_TRY(cmd.SetComputePipeline(p.pipeline));
            DUCT_TRY(cmd.SetComputeBindGroup(0, p.layout, p.group));
            auto dispatch = parameters;
            for (std::uint32_t i = 0; i < p.submittedTraceTiles; ++i) {
                const auto index = trace ? p.occupied[p.receiver][p.traceTile + i] : 0;
                dispatch.tileOrigin =
                    DUCT_LM_PACK16((index % tilesPerRow) * side, (index / tilesPerRow) * side);
                // Trace dispatches in this pass write disjoint texel ranges.
                DUCT_TRY(cmd.PushConstants(p.layout, ShaderStageMask::Compute, 0,
                                           std::as_bytes(std::span{&dispatch, 1})));
                DUCT_TRY(cmd.Dispatch((side + 7) / 8, (side + 7) / 8, 1));
            }
            if (trace && p.timer.IsValid()) {
                DUCT_TRY(cmd.WriteTimestamp(p.timer, 1));
                DUCT_TRY(cmd.ResolveTimestamps(p.timer, 0, 2));
            }
            return Result<void>::Ok();
        },
        {.hasSideEffects = true}));
    // Both views are UAVs in the immutable shader ABI, even though the scene view is read-only
    // in shader code. ReadWriteStorage keeps the write-to-read dependency across submissions.
    DUCT_TRY(b.ReadWriteStorage(scene));
    DUCT_TRY(b.Read(alpha, ResourceState::ShaderRead, fg::FrameAccessStage::ComputeShader,
                    fg::FrameQueueIntent::Compute));
    if (tlas != fg::kInvalidResourceHandle) {
        DUCT_TRY(b.ReadAccelerationStructure(tlas, fg::FrameAccessStage::ComputeShader,
                                             fg::FrameQueueIntent::Graphics));
    }
    DUCT_TRY(b.ReadWriteStorage(work));
    if (p.pass == 5)
        DUCT_TRY(p.Readback(b, work, tile.size));
    return Result<void>::Ok();
}

auto LightmapBakeGpuProcessor::FinishFrame(std::optional<GpuRetirementToken> submitted)
    -> Result<void> {
    auto& p = *impl_;
    if (!std::exchange(p.recorded, false))
        return Result<void>::Ok();
    if (!submitted) {
        if (p.ticket.IsValid()) {
            DUCT_TRY(p.gpu.AbortReadback(p.ticket));
            p.ticket = {};
        }
        return Result<void>::Ok();
    }
    p.lastUse = submitted;
    p.pending = true;
    ++p.submittedFrames;
    if (p.building) {
        p.rayScene.RecordBuildSubmission(*submitted);
        return Result<void>::Ok();
    }
    p.receiverUploaded = true;
    p.rayScene.RecordSubmission(*submitted);
    p.workState = p.pass == 5 ? ResourceState::CopySrc : ResourceState::ShaderWrite;
    if (p.ticket.IsValid())
        DUCT_TRY(p.gpu.SubmitReadback(p.ticket, *submitted));
    return Result<void>::Ok();
}

auto LightmapBakeGpuProcessor::Poll() -> Result<void> {
    auto& p = *impl_;
    if (p.device.IsDeviceLost())
        return Result<void>::Err(ErrorCode::DeviceLost, "Lightmap bake device lost",
                                 ErrorSubsystem::Rendering);
    if (p.readbackError && !p.cancelled)
        return Result<void>::Err(Error{*p.readbackError});
    if (!p.pending || !p.device.IsGpuProgressRetired(p.lastUse->progress))
        return Result<void>::Ok();
    if (p.building) {
        DUCT_TRY_ASSIGN(const bool ready, p.rayScene.PollHardwareBuild());
        p.pending = !ready;
        return Result<void>::Ok();
    }
    if (p.pass != 0)
        p.denoiseExportNs += std::chrono::duration<double, std::nano>(
                                 std::chrono::steady_clock::now() - p.recordedAt)
                                 .count();
    const auto tile = p.tiles[p.receiver];
    if (p.ticket.IsValid()) {
        const auto page = p.tileLayout.pitch * static_cast<std::size_t>(tile.size);
        std::vector<std::byte> bytes(p.cancelled ? 0 : page * 2);
        DUCT_TRY(p.gpu.FinishReadback(p.ticket, bytes));
        if (!p.cancelled) {
            for (std::size_t half = 0; half < 2; ++half) {
                for (std::size_t row = 0; row < tile.size; ++row) {
                    const auto* src = bytes.data() + page * half + p.tileLayout.pitch * row;
                    for (std::uint32_t channel = 0; channel < 4 * tile.size; ++channel) {
                        std::uint16_t word;
                        std::memcpy(&word, src + channel * sizeof(word), sizeof(word));
                        if ((word & 0x7c00U) == 0x7c00U) {
                            p.pending = false;
                            p.readbackError.emplace(
                                ErrorCode::InvalidData,
                                std::format("Non-finite lightmap channel for receiver {} tile "
                                            "({}, {}, {}) page {} pixel ({}, {}), channel {}",
                                            p.receiver, tile.x, tile.y, tile.size,
                                            half == 0 ? "L0" : "L1", tile.x + channel / 4,
                                            tile.y + row, channel % 4),
                                ErrorSubsystem::Rendering);
                            return Result<void>::Err(Error{*p.readbackError});
                        }
                    }
                    std::memcpy(p.pixels.data() +
                                    8ULL * ((half * p.height + tile.y + row) * p.width + tile.x),
                                src, 8ULL * tile.size);
                }
            }
            ++p.completedWork;
            ++p.receiver;
            p.receiverUploaded = false;
            p.traceTile = p.start = p.pass = 0;
            p.pairBudget = 1;
            p.traceTileNs = 0.0;
        }
    } else if (!p.cancelled && p.pass == 0) {
        const auto& limits = p.device.GetFeatureProfile().limits;
        if (p.timer.IsValid()) {
            std::array<std::uint64_t, 2> ticks{};
            DUCT_TRY_ASSIGN(const bool ready, p.device.ReadTimestamps(p.timer, 0, 2, ticks));
            const auto ns = ready ? TimestampDeltaNs(ticks[0], ticks[1], limits.timestampValidBits,
                                                     limits.timestampPeriodNs)
                                  : 0.0;
            const auto nsPerTile = ns / p.submittedTraceTiles;
            p.traceNs += ns;
            p.traceTileNs = p.batch == p.pairs ? nsPerTile : 0.0;
            if (nsPerTile <= 0) {
                p.pairBudget = 1;
            } else if (p.batch == p.pairBudget) {
                // Do not tune from a tail truncated to the pairs left in this tile.
                p.pairBudget = static_cast<std::uint32_t>(std::clamp(
                    kTraceBudgetNs * p.batch / nsPerTile, 1.0, static_cast<double>(p.pairs)));
            }
        }
        p.completedWork += static_cast<std::uint64_t>(p.batch) * p.submittedTraceTiles;
        p.start += p.batch;
        if (p.start == p.pairs) {
            p.start = 0;
            p.traceTile += p.submittedTraceTiles;
            if (p.traceTile == p.occupied[p.receiver].size())
                ++p.pass;
        }
    } else if (!p.cancelled) {
        ++p.completedWork;
        ++p.pass;
    }
    p.pending = false;
    return Result<void>::Ok();
}

bool LightmapBakeGpuProcessor::IsComplete() const noexcept {
    const auto& p = *impl_;
    return !p.recorded && !p.pending &&
           (p.cancelled || (!p.readbackError && p.receiver == p.tiles.size()));
}

auto LightmapBakeGpuProcessor::CompletedTiles() const noexcept -> std::uint32_t {
    return impl_->receiver;
}

auto LightmapBakeGpuProcessor::Progress() const noexcept -> LightmapBakeGpuProgress {
    const auto& p = *impl_;
    return {.percent = static_cast<std::uint32_t>(100 * p.completedWork / p.totalWork),
            .skippedTraceTiles = p.skippedTraceTiles,
            .totalTraceTiles = p.totalTraceTiles,
            .submittedFrames = p.submittedFrames,
            .traceNs = p.traceNs,
            .denoiseExportNs = p.denoiseExportNs};
}

auto LightmapBakeGpuProcessor::TakePixels() -> std::vector<std::byte> {
    if (!IsComplete() || impl_->cancelled)
        return {};
    return std::exchange(impl_->pixels, {});
}

void LightmapBakeGpuProcessor::Cancel() noexcept {
    impl_->cancelled = true;
}

void LightmapBakeGpuProcessor::NotifyUntrackableSubmission() noexcept {
    impl_->untrackable = true;
    if (impl_->recorded)
        impl_->rayScene.NotifyUntrackableSubmission();
    Cancel();
}

auto LightmapBakeGpuProcessor::Shutdown() -> Result<void> {
    auto& p = *impl_;
    Cancel();
    if (p.device.IsDeviceLost()) {
        if (p.ticket.IsValid()) {
            DUCT_TRY(p.gpu.AbortReadback(p.ticket));
            p.ticket = {};
        }
    } else {
        if (p.untrackable)
            p.device.WaitIdle();
        if (p.pending && !p.device.IsGpuProgressRetired(p.lastUse->progress))
            DUCT_TRY(p.device.WaitForFrameCompletion(p.frame));
        DUCT_TRY(FinishFrame(std::nullopt));
        DUCT_TRY(Poll());
        if (p.group.IsValid() || p.work.IsValid() || p.staging.IsValid() || p.readback.IsValid()) {
            auto token = p.lastUse;
            if (!token) {
                DUCT_TRY_ASSIGN(token, p.device.IssueCompletedRetirementToken(
                                           GpuQueueClass::Graphics, "lightmap_bake_unused"));
            }
            if (p.group.IsValid()) {
                DUCT_TRY(p.gpu.RetireBindGroup(p.group, *token));
                p.group.Reset();
            }
            for (auto* buffer : {&p.work, &p.staging, &p.readback}) {
                if (buffer->IsValid()) {
                    DUCT_TRY(p.gpu.RetireBuffer(*buffer, *token));
                    buffer->Reset();
                }
            }
        }
    }
    if (p.timer.IsValid())
        p.device.DestroyTimestampQueryPool(std::exchange(p.timer, {}));
    if (p.pipeline.IsValid())
        p.device.DestroyComputePipeline(std::exchange(p.pipeline, {}));
    if (p.layout.IsValid())
        p.device.DestroyPipelineLayout(std::exchange(p.layout, {}));
    if (p.groupLayout.IsValid())
        p.device.DestroyBindGroupLayout(std::exchange(p.groupLayout, {}));
    if (p.shader.IsValid())
        p.device.DestroyShaderModule(std::exchange(p.shader, {}));
    return Result<void>::Ok();
}

} // namespace duct::render_runtime
