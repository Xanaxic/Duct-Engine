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
constexpr std::uint64_t kHeaderBytes = DUCT_LM_HEADER_WORDS * kWordBytes;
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

auto Layout(std::uint32_t width, std::uint32_t height, std::uint32_t coreWidth,
            std::uint32_t coreHeight, const DeviceLimits& limits) -> Result<TileLayout> {
    if (!width || !height || width > 65535 || height > 65535)
        return Result<TileLayout>::Err(Invalid("Lightmap dispatch extent exceeds local indexing"));
    const auto pitch =
        Align(8ULL * coreWidth, std::lcm(16ULL, std::max(limits.bufferCopyRowPitchAlignment,
                                                         limits.textureUploadRowPitchAlignment)));
    const auto align = std::lcm(
        16ULL, std::max(limits.bufferCopyOffsetAlignment, limits.textureUploadOffsetAlignment));
    const auto upper = Align(kHeaderBytes + 10ULL * width * height * kWordBytes, align);
    const auto lower = Align(upper + pitch * coreHeight, align);
    const auto bytes = lower + pitch * coreHeight;
    if (bytes / kWordBytes > std::numeric_limits<std::uint32_t>::max() ||
        pitch > std::numeric_limits<std::uint32_t>::max())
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
    LightmapBakeBlock block{};
    std::vector<std::uint32_t> occupied;
    std::uint64_t completedWork = 0, totalWork = 0;
    std::uint32_t skippedTraceTiles = 0, totalTraceTiles = 0, submittedFrames = 0;
    bool receiverUploaded = false;
    std::vector<std::byte> pixels;
    std::uint64_t stagingBytes = 0, copyBytes = 0;
    std::uint64_t workBytes = 0, readbackBytes = 0;
    std::uint32_t maxEdge = 0, pairs = 0, pairBudget = 1;
    std::uint32_t traceTile = 0, start = 0;
    bool blockActive = false, blockComplete = false;
    std::uint32_t pass = 0; // 0=trace, 1..3=filter, 4=encode, 5=pack/readback
    std::uint32_t batch = 0, submittedTraceTiles = 0;
    double traceTileNs = 0.0;
    double traceNs = 0.0, denoiseExportNs = 0.0;
    std::chrono::steady_clock::time_point recordedAt;
    TileLayout tileLayout{};
    ResourceState workState = ResourceState::Common;
    bool recorded = false, pending = false, cancelled = false, untrackable = false;

    auto Initialize(const shader::Package& package, std::uint32_t maxSize) -> Result<void> {
        const auto& limits = device.GetFeatureProfile().limits;
        DUCT_TRY_ASSIGN(const auto maximum, Layout(maxSize, maxSize, maxSize, maxSize, limits));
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
        const auto bindings = rayScene.TraceLayout();
        if ((bindings.size() == 4) != package.featureSet.inlineRayQuery)
            return Result<void>::Err(Invalid("Lightmap shader does not match the ray bake scene"));
        DUCT_TRY_ASSIGN(groupLayout, device.CreateBindGroupLayout({.bindings = bindings}));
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
        DUCT_TRY(rayScene.BindTrace(group, work, workBytes),
                 "Lightmap storage or ray query binding rejected by device");
        stagingBytes = kHeaderBytes + kItemBytes * maxSize * maxSize;
        DUCT_TRY_ASSIGN(staging, gpu.CreateBuffer({.size = stagingBytes,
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

    void PlanTraceTiles(std::span<const std::byte> items) {
        const auto columns = (block.width + kTraceTile - 1) / kTraceTile;
        const auto rows = (block.height + kTraceTile - 1) / kTraceTile;
        std::vector<bool> nonempty(std::size_t{columns} * rows);
        for (std::uint32_t y = 0; y < block.height; ++y) {
            for (std::uint32_t x = 0; x < block.width; ++x) {
                std::uint32_t valid;
                std::memcpy(&valid,
                            items.data() + (std::uint64_t{y} * block.width + x) * kItemBytes +
                                kItemValidOffset,
                            sizeof(valid));
                if (valid != 0)
                    nonempty[(y / kTraceTile) * columns + x / kTraceTile] = true;
            }
        }
        occupied.clear();
        for (std::uint32_t i = 0; i < nonempty.size(); ++i)
            if (nonempty[i])
                occupied.push_back(i);
        totalTraceTiles += columns * rows;
        skippedTraceTiles += columns * rows - static_cast<std::uint32_t>(occupied.size());
        totalWork += occupied.size() * static_cast<std::uint64_t>(pairs) + kPostSteps;
    }

    auto UploadRows(fg::Builder& b, fg::ResourceHandle dst) -> Result<void> {
        const auto count = copyBytes;
        const auto src =
            b.ImportBuffer("Lightmap receiver upload", staging,
                           {.sizeBytes = stagingBytes,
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

auto LightmapBakeGpuProcessor::RequiredWorkspace(const rhi::Device& device,
                                                 std::uint32_t maxWorkEdge)
    -> Result<LightmapWorkspaceBytes> {
    const auto& limits = device.GetFeatureProfile().limits;
    const auto side = maxWorkEdge;
    DUCT_TRY_ASSIGN(const auto layout, Layout(side, side, side, side, limits));
    if (layout.bytes > limits.maxStorageBufferRange)
        return Result<LightmapWorkspaceBytes>::Err(
            Invalid("Lightmap work block exceeds storage-buffer range"));
    DUCT_TRY_ASSIGN(const auto work, device.GetPlacedBufferRequirements(
                                         {.size = layout.bytes, .usage = kStorageUsage},
                                         GpuMemoryDomain::DeviceLocal));
    DUCT_TRY_ASSIGN(const auto upload, device.GetPlacedBufferRequirements(
                                           {.size = kHeaderBytes + kItemBytes * side * side,
                                            .usage = BufferUsage::TransferSrc,
                                            .memoryUsage = MemoryUsage::CpuToGpu},
                                           GpuMemoryDomain::Upload));
    DUCT_TRY_ASSIGN(const auto readback,
                    device.GetPlacedBufferRequirements({.size = 2ULL * layout.pitch * side,
                                                        .usage = BufferUsage::TransferDst,
                                                        .memoryUsage = MemoryUsage::GpuToCpu},
                                                       GpuMemoryDomain::Readback));
    return Result<LightmapWorkspaceBytes>::Ok(
        {work.requiredAllocationSize,
         upload.requiredAllocationSize + readback.requiredAllocationSize});
}

auto LightmapBakeGpuProcessor::Create(RayBakeGpuScene& scene, const shader::Package& package,
                                      std::uint32_t maxWorkEdge, std::uint32_t pairs)
    -> Result<std::unique_ptr<LightmapBakeGpuProcessor>> {
    if (!scene.HasStorage() || pairs == 0)
        return Result<std::unique_ptr<LightmapBakeGpuProcessor>>::Err(
            Invalid("Invalid lightmap work or pair count"));
    auto owner = std::unique_ptr<LightmapBakeGpuProcessor>(
        new LightmapBakeGpuProcessor(scene.GetRuntime(), scene));
    auto& p = *owner->impl_;
    DUCT_TRY(p.Initialize(package, maxWorkEdge));
    p.maxEdge = maxWorkEdge;
    p.pairs = pairs;
    return Result<std::unique_ptr<LightmapBakeGpuProcessor>>::Ok(std::move(owner));
}

auto LightmapBakeGpuProcessor::BeginBlock(LightmapBakeBlock block,
                                          std::span<const std::byte> texels) -> Result<void> {
    auto& p = *impl_;
    if (p.pending || p.recorded || p.cancelled || p.readbackError ||
        (p.blockActive && !p.blockComplete))
        return Result<void>::Err(ErrorCode::InvalidState, "Lightmap GPU block is not available",
                                 ErrorSubsystem::Rendering);
    if (block.width > p.maxEdge || block.height > p.maxEdge || !block.coreW || !block.coreH ||
        std::uint64_t{block.coreX} + block.coreW > block.width ||
        std::uint64_t{block.coreY} + block.coreH > block.height ||
        std::uint64_t{block.originX} + block.width > block.receiverW ||
        std::uint64_t{block.originY} + block.height > block.receiverH ||
        texels.size() != kItemBytes * block.width * block.height)
        return Result<void>::Err(Invalid("Invalid lightmap work block geometry"));
    DUCT_TRY_ASSIGN(p.tileLayout, Layout(block.width, block.height, block.coreW, block.coreH,
                                         p.device.GetFeatureProfile().limits));
    p.block = block;
    p.PlanTraceTiles(texels);
    const std::array<std::uint32_t, 16> header{block.receiver,
                                               block.seedLo,
                                               block.seedHi,
                                               p.pairs,
                                               block.receiverW,
                                               block.receiverH,
                                               block.originX,
                                               block.originY,
                                               block.width,
                                               block.height,
                                               block.coreX,
                                               block.coreY,
                                               block.coreW,
                                               block.coreH,
                                               0,
                                               0};
    static_assert(sizeof(header) == kHeaderBytes);
    DUCT_TRY(p.device.WriteBuffer(p.staging, 0, std::as_bytes(std::span{header})));
    DUCT_TRY(p.device.WriteBuffer(p.staging, kHeaderBytes, texels));
    p.copyBytes = kHeaderBytes + texels.size();
    p.pixels.clear();
    p.blockActive = true;
    p.blockComplete = false;
    p.receiverUploaded = false;
    p.traceTile = p.start = p.pass = 0;
    return Result<void>::Ok();
}

auto LightmapBakeGpuProcessor::Append(fg::Graph& graph, FrameResourceContext frame)
    -> Result<void> {
    auto& p = *impl_;
    if (p.cancelled || p.readbackError || p.pending || p.recorded || !p.blockActive ||
        p.blockComplete)
        return Result<void>::Ok();
    auto& b = graph.GetBuilder();
    const auto block = p.block;
    const auto n = block.width * block.height;
    DUCT_TRY_ASSIGN(const auto traceInputs, p.rayScene.ImportTrace(b));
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
        DUCT_TRY(p.UploadRows(b, work));
    const auto& occupied = p.occupied;
    if (p.pass == 0 && occupied.empty())
        p.pass = 1;
    constexpr std::array operations{DUCT_LM_TRACE_BATCH,      DUCT_LM_DENOISE_ATROUS,
                                    DUCT_LM_DENOISE_ATROUS,   DUCT_LM_DENOISE_ATROUS,
                                    DUCT_LM_ENCODE_DIRECTION, DUCT_LM_DILATE_AND_PACK};
    constexpr std::array steps{0U, 1U, 2U, 4U, 0U, 0U};
    const bool trace = p.pass == 0;
    const auto tilesPerRow = (block.width + kTraceTile - 1) / kTraceTile;
    const auto width = p.pass == 5 ? block.coreW : block.width;
    const auto height = p.pass == 5 ? block.coreH : block.height;
    p.batch = trace ? std::min(p.pairBudget, p.pairs - p.start) : 0;
    p.submittedTraceTiles = 1;
    if (trace && p.start == 0 && p.batch == p.pairs && p.traceTileNs > 0) {
        const auto remaining = static_cast<std::uint32_t>(occupied.size()) - p.traceTile;
        p.submittedTraceTiles = static_cast<std::uint32_t>(
            std::clamp(kTraceBudgetNs / p.traceTileNs, 1.0,
                       static_cast<double>(std::min(remaining, kMaxTraceTilesPerFrame))));
    }
    const LightmapBakeParameters parameters{.control =
                                                DUCT_LM_CONTROL(operations[p.pass], steps[p.pass]),
                                            .tileOrigin = 0,
                                            .tileExtent = DUCT_LM_PACK16(width, height),
                                            .pairStart = trace ? p.start : 0,
                                            .pairCount = trace ? p.batch : 0,
                                            .items = DUCT_LM_HEADER_WORDS,
                                            .accum = DUCT_LM_HEADER_WORDS + 4 * n,
                                            .ping = DUCT_LM_HEADER_WORDS + 6 * n,
                                            .pong = DUCT_LM_HEADER_WORDS + 8 * n,
                                            .rowPitchUints = p.tileLayout.pitch / 4,
                                            .upper = p.tileLayout.upper,
                                            .lower = p.tileLayout.lower};
    DUCT_TRY(b.BeginPass(
        "Lightmap ray bake", fg::PassType::Compute,
        [&p, trace, parameters, width, height, tilesPerRow](fg::ExecuteContext& c) -> Result<void> {
            auto& cmd = c.commandList;
            if (trace && p.timer.IsValid()) {
                DUCT_TRY(cmd.ResetTimestamps(p.timer, 0, 2));
                DUCT_TRY(cmd.WriteTimestamp(p.timer, 0));
            }
            DUCT_TRY(cmd.SetComputePipeline(p.pipeline));
            DUCT_TRY(cmd.SetComputeBindGroup(0, p.layout, p.group));
            auto dispatch = parameters;
            for (std::uint32_t i = 0; i < p.submittedTraceTiles; ++i) {
                std::uint32_t w = width, h = height;
                if (trace) {
                    const auto index = p.occupied[p.traceTile + i];
                    const auto x = (index % tilesPerRow) * kTraceTile;
                    const auto y = (index / tilesPerRow) * kTraceTile;
                    dispatch.tileOrigin = DUCT_LM_PACK16(x, y);
                    w = std::min(kTraceTile, width - x);
                    h = std::min(kTraceTile, height - y);
                    dispatch.tileExtent = DUCT_LM_PACK16(w, h);
                }
                // Trace dispatches in this pass write disjoint texel ranges.
                DUCT_TRY(cmd.PushConstants(p.layout, ShaderStageMask::Compute, 0,
                                           std::as_bytes(std::span{&dispatch, 1})));
                DUCT_TRY(cmd.Dispatch((w + 7) / 8, (h + 7) / 8, 1));
            }
            if (trace && p.timer.IsValid()) {
                DUCT_TRY(cmd.WriteTimestamp(p.timer, 1));
                DUCT_TRY(cmd.ResolveTimestamps(p.timer, 0, 2));
            }
            return Result<void>::Ok();
        },
        {.hasSideEffects = true}));
    DUCT_TRY(p.rayScene.ReadTrace(b, traceInputs));
    DUCT_TRY(b.ReadWriteStorage(work));
    if (p.pass == 5)
        DUCT_TRY(p.Readback(b, work, block.coreH));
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
    if (p.pass != 0)
        p.denoiseExportNs += std::chrono::duration<double, std::nano>(
                                 std::chrono::steady_clock::now() - p.recordedAt)
                                 .count();
    const auto block = p.block;
    if (p.ticket.IsValid()) {
        const auto page = p.tileLayout.pitch * static_cast<std::size_t>(block.coreH);
        std::vector<std::byte> bytes(p.cancelled ? 0 : page * 2);
        DUCT_TRY(p.gpu.FinishReadback(p.ticket, bytes));
        p.ticket = {};
        if (!p.cancelled) {
            p.pixels.resize(16ULL * block.coreW * block.coreH);
            for (std::size_t half = 0; half < 2; ++half) {
                for (std::size_t row = 0; row < block.coreH; ++row) {
                    const auto* src = bytes.data() + page * half + p.tileLayout.pitch * row;
                    for (std::uint32_t channel = 0; channel < 4 * block.coreW; ++channel) {
                        std::uint16_t word;
                        std::memcpy(&word, src + channel * sizeof(word), sizeof(word));
                        if ((word & 0x7c00U) == 0x7c00U) {
                            p.pending = false;
                            p.pixels.clear();
                            p.readbackError.emplace(
                                ErrorCode::InvalidData,
                                std::format("Non-finite lightmap channel for receiver {} block "
                                            "({}, {}, {} x {}) plane {} pixel ({}, {}), channel {}",
                                            block.receiver, block.originX, block.originY,
                                            block.coreW, block.coreH, half == 0 ? "L0" : "L1",
                                            block.originX + block.coreX + channel / 4,
                                            block.originY + block.coreY + row, channel % 4),
                                ErrorSubsystem::Rendering);
                            return Result<void>::Err(Error{*p.readbackError});
                        }
                    }
                    std::memcpy(p.pixels.data() + 8ULL * (half * block.coreH + row) * block.coreW,
                                src, 8ULL * block.coreW);
                }
            }
            ++p.completedWork;
            p.blockComplete = true;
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
            if (p.traceTile == p.occupied.size())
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
    return !p.recorded && !p.pending && (p.cancelled || (!p.readbackError && p.blockComplete));
}

auto LightmapBakeGpuProcessor::Progress() const noexcept -> LightmapBakeGpuProgress {
    const auto& p = *impl_;
    return {.percent = p.totalWork == 0
                           ? 0U
                           : static_cast<std::uint32_t>(100 * p.completedWork / p.totalWork),
            .skippedTraceTiles = p.skippedTraceTiles,
            .totalTraceTiles = p.totalTraceTiles,
            .submittedFrames = p.submittedFrames,
            .traceNs = p.traceNs,
            .denoiseExportNs = p.denoiseExportNs};
}

auto LightmapBakeGpuProcessor::CorePixels() const noexcept -> std::span<const std::byte> {
    if (!impl_->blockComplete || impl_->cancelled || impl_->readbackError)
        return {};
    return impl_->pixels;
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
