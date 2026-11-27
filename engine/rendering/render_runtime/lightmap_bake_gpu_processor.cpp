#include "lightmap_bake_gpu_processor.h"

#include "ray_bake_gpu_scene.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "shaders/src/common/lightmap_bake_constants.inc"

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
constexpr std::uint32_t kMaxPairBatch = 32, kMinPairBatch = 8;
constexpr double kTraceBudgetNs = 28.0e6;
constexpr auto kTraceLanes = DUCT_LM_GROUP_SIZE * DUCT_LM_GROUP_SIZE;

constexpr auto ActiveBytes(std::uint64_t count) noexcept -> std::uint64_t {
    return ((count + 3) / 4) * kWordBytes;
}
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
            std::uint32_t coreHeight, std::uint64_t activeCount, const DeviceLimits& limits)
    -> Result<TileLayout> {
    if (!width || !height || width > 65535 || height > 65535)
        return Result<TileLayout>::Err(Invalid("Lightmap dispatch extent exceeds local indexing"));
    const auto align = std::lcm(
        16ULL, std::max(limits.bufferCopyOffsetAlignment, limits.textureUploadOffsetAlignment));
    const auto pitch =
        Align(8ULL * coreWidth, std::lcm(align, std::max(limits.bufferCopyRowPitchAlignment,
                                                         limits.textureUploadRowPitchAlignment)));
    const auto upper =
        Align(kHeaderBytes + ActiveBytes(activeCount) +
                  std::uint64_t{DUCT_LM_WORDS_PER_TEXEL} * width * height * kWordBytes,
              align);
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
    std::uint32_t activeCount = 0, items = 0;
    std::uint64_t completedWork = 0, totalWork = 0;
    std::uint64_t traceTexels = 0;
    std::uint32_t traceDispatches = 0, submittedFrames = 0;
    bool receiverUploaded = false;
    std::vector<std::byte> pixels;
    std::uint64_t stagingBytes = 0, copyBytes = 0;
    std::uint64_t workBytes = 0, readbackBytes = 0;
    std::uint32_t maxEdge = 0, maxCore = 0, pairs = 0, pilot = 0;
    std::uint32_t activeStart = 0, start = 0;
    bool blockActive = false, blockComplete = false;
    bool filtering = false;
    std::uint32_t batch = 0, traceCount = 0, readRows = 0, bandRows = 0;
    double texelPairNs = 0.0;
    double traceNs = 0.0, denoiseExportNs = 0.0, filterGpuNs = 0.0, readbackNs = 0.0;
    std::chrono::steady_clock::time_point recordedAt;
    TileLayout tileLayout{};
    ResourceState workState = ResourceState::Common;
    bool recorded = false, pending = false, cancelled = false, untrackable = false;

    auto Initialize(const shader::Package& package, std::uint32_t maxSize, std::uint32_t core)
        -> Result<void> {
        const auto& limits = device.GetFeatureProfile().limits;
        DUCT_TRY_ASSIGN(const auto maximum, Layout(maxSize, maxSize, core, core,
                                                   std::uint64_t{maxSize} * maxSize, limits));
        workBytes = maximum.bytes;
        readbackBytes = std::min<std::uint64_t>(std::uint64_t{2} * maximum.pitch * core,
                                                gpu.ReadbackQueueCapacityBytes());
        if (readbackBytes < 2ULL * maximum.pitch)
            return Result<void>::Err(Invalid("Lightmap readback queue cannot hold one output row"));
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
        stagingBytes = kHeaderBytes + kItemBytes * maxSize * maxSize +
                       ActiveBytes(std::uint64_t{maxSize} * maxSize);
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
                                       {.count = 2, .debugName = "lightmap_batch"}));
        }
        return Result<void>::Ok();
    }

    void PlanTrace(std::uint32_t segmentEnd) {
        const auto pairWork =
            texelPairNs > 0 ? kTraceBudgetNs / texelPairNs
                            : static_cast<double>(std::min(activeCount, 65536u)) * kMinPairBatch;
        if (activeStart == 0) {
            const auto pairsPerTexel = static_cast<std::uint32_t>(
                std::clamp(pairWork / activeCount, static_cast<double>(kMinPairBatch),
                           static_cast<double>(kMaxPairBatch)));
            batch = std::min(pairsPerTexel, segmentEnd - start);
        }
        const auto left = activeCount - activeStart;
        traceCount = static_cast<std::uint32_t>(
            std::clamp(pairWork / batch, static_cast<double>(std::min(left, kTraceLanes)),
                       static_cast<double>(left)));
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

    auto Dispatch(CommandList& cmd, const LightmapBakeParameters& params) -> Result<void> {
        DUCT_TRY(cmd.SetComputePipeline(pipeline));
        DUCT_TRY(cmd.SetComputeBindGroup(0, layout, group));
        DUCT_TRY(cmd.PushConstants(layout, ShaderStageMask::Compute, 0,
                                   std::as_bytes(std::span{&params, 1})));
        if (params.control == DUCT_LM_TRACE_BATCH) {
            const auto groups = (std::uint64_t{params.tileExtent} + kTraceLanes - 1) / kTraceLanes;
            const auto x = std::min<std::uint64_t>(groups, DUCT_LM_TRACE_GROUPS_X);
            return cmd.Dispatch(static_cast<std::uint32_t>(x),
                                static_cast<std::uint32_t>((groups + x - 1) / x), 1);
        }
        const auto w = params.tileExtent & 65535u;
        const auto h = params.tileExtent >> 16u;
        return cmd.Dispatch((w + 7) / 8, (h + 7) / 8, 1);
    }

    auto BeginTiming(CommandList& cmd) -> Result<void> {
        if (!timer.IsValid())
            return Result<void>::Ok();
        DUCT_TRY(cmd.ResetTimestamps(timer, 0, 2));
        return cmd.WriteTimestamp(timer, 0);
    }

    auto EndTiming(CommandList& cmd) -> Result<void> {
        if (!timer.IsValid())
            return Result<void>::Ok();
        DUCT_TRY(cmd.WriteTimestamp(timer, 1));
        return cmd.ResolveTimestamps(timer, 0, 2);
    }

    auto Readback(fg::Builder& b, fg::ResourceHandle src) -> Result<void> {
        bandRows = static_cast<std::uint32_t>(std::min<std::uint64_t>(
            block.coreH - readRows, readbackBytes / (2ULL * tileLayout.pitch)));
        const auto page = tileLayout.pitch * static_cast<std::uint64_t>(bandRows);
        const auto offset = tileLayout.pitch * static_cast<std::uint64_t>(readRows);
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
        DUCT_TRY(
            b.BeginPass("Lightmap readback receiver", fg::PassType::Copy,
                        [this, page, offset](fg::ExecuteContext& c) -> Result<void> {
                            DUCT_TRY(c.commandList.CopyBufferRegion(
                                work, tileLayout.upper * kWordBytes + offset, readback, 0, page));
                            return c.commandList.CopyBufferRegion(
                                work, tileLayout.lower * kWordBytes + offset, readback, page, page);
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
                                                 std::uint32_t maxWorkEdge,
                                                 std::uint32_t maxCoreEdge)
    -> Result<LightmapWorkspaceBytes> {
    const auto& limits = device.GetFeatureProfile().limits;
    const auto side = maxWorkEdge;
    const auto core = maxCoreEdge == 0 ? side : maxCoreEdge;
    DUCT_TRY_ASSIGN(const auto layout,
                    Layout(side, side, core, core, std::uint64_t{side} * side, limits));
    if (layout.bytes > limits.maxStorageBufferRange)
        return Result<LightmapWorkspaceBytes>::Err(
            Invalid("Lightmap work block exceeds storage-buffer range"));
    DUCT_TRY_ASSIGN(const auto work, device.GetPlacedBufferRequirements(
                                         {.size = layout.bytes, .usage = kStorageUsage},
                                         GpuMemoryDomain::DeviceLocal));
    DUCT_TRY_ASSIGN(const auto upload, device.GetPlacedBufferRequirements(
                                           {.size = kHeaderBytes + kItemBytes * side * side +
                                                    ActiveBytes(std::uint64_t{side} * side),
                                            .usage = BufferUsage::TransferSrc,
                                            .memoryUsage = MemoryUsage::CpuToGpu},
                                           GpuMemoryDomain::Upload));
    DUCT_TRY_ASSIGN(const auto readback,
                    device.GetPlacedBufferRequirements({.size = 2ULL * layout.pitch * core,
                                                        .usage = BufferUsage::TransferDst,
                                                        .memoryUsage = MemoryUsage::GpuToCpu},
                                                       GpuMemoryDomain::Readback));
    return Result<LightmapWorkspaceBytes>::Ok(
        {work.requiredAllocationSize,
         upload.requiredAllocationSize + readback.requiredAllocationSize});
}

auto LightmapBakeGpuProcessor::Create(RayBakeGpuScene& scene, const shader::Package& package,
                                      std::uint32_t maxWorkEdge, std::uint32_t fixedPairs,
                                      std::uint32_t maxCoreEdge)
    -> Result<std::unique_ptr<LightmapBakeGpuProcessor>> {
    if (!scene.HasStorage())
        return Result<std::unique_ptr<LightmapBakeGpuProcessor>>::Err(
            Invalid("Invalid lightmap work or pair count"));
    auto owner = std::unique_ptr<LightmapBakeGpuProcessor>(
        new LightmapBakeGpuProcessor(scene.GetRuntime(), scene));
    auto& p = *owner->impl_;
    p.maxCore = maxCoreEdge == 0 ? maxWorkEdge : maxCoreEdge;
    DUCT_TRY(p.Initialize(package, maxWorkEdge, p.maxCore));
    p.maxEdge = maxWorkEdge;
    p.pilot = fixedPairs == 0 ? DUCT_LM_PILOT_PAIRS : 0;
    p.pairs = fixedPairs == 0 ? p.pilot + DUCT_LM_FINAL_MAX_PAIRS : fixedPairs;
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
        block.coreW > p.maxCore || block.coreH > p.maxCore ||
        std::uint64_t{block.coreX} + block.coreW > block.width ||
        std::uint64_t{block.coreY} + block.coreH > block.height ||
        std::uint64_t{block.originX} + block.width > block.receiverW ||
        std::uint64_t{block.originY} + block.height > block.receiverH ||
        texels.size() != kItemBytes * block.width * block.height)
        return Result<void>::Err(Invalid("Invalid lightmap work block geometry"));
    std::vector<std::uint32_t> active;
    const auto texelCount = block.width * block.height;
    for (std::uint32_t i = 0; i < texelCount; ++i) {
        std::uint32_t valid;
        std::memcpy(&valid, texels.data() + i * kItemBytes + kItemValidOffset, sizeof(valid));
        if (valid != 0)
            active.push_back(i);
    }
    p.activeCount = static_cast<std::uint32_t>(active.size());
    p.traceTexels += p.activeCount;
    p.totalWork += std::uint64_t{p.activeCount} * p.pairs + 1;
    const auto activeBytes = ActiveBytes(p.activeCount);
    p.items = static_cast<std::uint32_t>(DUCT_LM_HEADER_WORDS + activeBytes / kWordBytes);
    DUCT_TRY_ASSIGN(p.tileLayout, Layout(block.width, block.height, block.coreW, block.coreH,
                                         p.activeCount, p.device.GetFeatureProfile().limits));
    p.block = block;
    const std::array<std::uint32_t, 16> header{
        block.receiver,  block.seedLo,    block.seedHi,      p.pilot,
        block.receiverW, block.receiverH, block.originX,     block.originY,
        block.width,     block.height,    block.coreX,       block.coreY,
        block.coreW,     block.coreH,     p.pairs - p.pilot, p.activeCount};
    static_assert(sizeof(header) == kHeaderBytes);
    DUCT_TRY(p.device.WriteBuffer(p.staging, 0, std::as_bytes(std::span{header})));
    if (p.activeCount != 0) {
        active.resize(static_cast<std::size_t>(activeBytes / sizeof(std::uint32_t)));
        DUCT_TRY(p.device.WriteBuffer(p.staging, kHeaderBytes, std::as_bytes(std::span{active})));
    }
    DUCT_TRY(p.device.WriteBuffer(p.staging, kHeaderBytes + activeBytes, texels));
    p.copyBytes = kHeaderBytes + activeBytes + texels.size();
    p.pixels.clear();
    p.blockActive = true;
    p.blockComplete = false;
    p.receiverUploaded = false;
    p.activeStart = p.start = 0;
    p.batch = p.readRows = 0;
    p.filtering = false;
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

    const auto signal = p.items + 4 * n;
    const LightmapBakeParameters base{.items = p.items,
                                      .accum = signal,
                                      .ping = signal,
                                      .pong = signal + 4 * n,
                                      .rowPitchUints = p.tileLayout.pitch / 4,
                                      .upper = p.tileLayout.upper,
                                      .lower = p.tileLayout.lower};
    p.filtering = p.start == p.pairs || p.activeCount == 0;
    if (!p.filtering) {
        DUCT_TRY_ASSIGN(const auto traceInputs, p.rayScene.ImportTrace(b));
        p.PlanTrace(p.start < p.pilot ? p.pilot : p.pairs);
        auto params = base;
        params.control = DUCT_LM_TRACE_BATCH;
        params.tileOrigin = p.activeStart;
        params.tileExtent = p.traceCount;
        params.pairStart = p.start;
        params.pairCount = p.batch;
        DUCT_TRY(b.BeginPass("Lightmap ray bake", fg::PassType::Compute,
                             [&p, params](fg::ExecuteContext& c) -> Result<void> {
                                 auto& cmd = c.commandList;
                                 DUCT_TRY(p.BeginTiming(cmd));
                                 DUCT_TRY(p.Dispatch(cmd, params));
                                 return p.EndTiming(cmd);
                             },
                             {.hasSideEffects = true}));
        DUCT_TRY(p.rayScene.ReadTrace(b, traceInputs));
        return b.ReadWriteStorage(work);
    }

    if (p.readRows != 0)
        return p.Readback(b, work);

    const auto appendFilter = [&](const char* name, std::uint32_t control, std::uint32_t halo,
                                  bool begin, bool end) -> Result<void> {
        auto params = base;
        params.control = control;
        if (control == DUCT_LM_DILATE_AND_PACK) {
            params.tileExtent = DUCT_LM_PACK16(block.coreW, block.coreH);
        } else {
            const auto x = block.coreX - std::min(block.coreX, halo);
            const auto y = block.coreY - std::min(block.coreY, halo);
            const auto w = std::min(block.width, block.coreX + block.coreW + halo) - x;
            const auto h = std::min(block.height, block.coreY + block.coreH + halo) - y;
            params.tileOrigin = DUCT_LM_PACK16(x, y);
            params.tileExtent = DUCT_LM_PACK16(w, h);
        }
        DUCT_TRY(b.BeginPass(name, fg::PassType::Compute,
                             [&p, params, begin, end](fg::ExecuteContext& c) -> Result<void> {
                                 auto& cmd = c.commandList;
                                 if (begin)
                                     DUCT_TRY(p.BeginTiming(cmd));
                                 DUCT_TRY(p.Dispatch(cmd, params));
                                 return end ? p.EndTiming(cmd) : Result<void>::Ok();
                             },
                             {.hasSideEffects = true}));
        // Declaring the storage hazard for every dispatch keeps real UAV barriers on both RHIs.
        return b.ReadWriteStorage(work);
    };
    DUCT_TRY(appendFilter("Lightmap guide", DUCT_LM_BUILD_GUIDE, DUCT_LM_HALO - 1, true, false));
    constexpr std::array steps{1U, 2U, 4U, 8U, 16U};
    std::uint32_t halo = DUCT_LM_HALO - 1;
    constexpr std::array passNames{"Lightmap a-trous 1", "Lightmap a-trous 2", "Lightmap a-trous 4",
                                   "Lightmap a-trous 8", "Lightmap a-trous 16"};
    bool readPong = false;
    for (std::size_t index = 0; index < steps.size(); ++index) {
        const auto step = steps[index];
        halo -= 2 * step;
        const auto control =
            DUCT_LM_CONTROL(DUCT_LM_DENOISE_ATROUS, step) | (readPong ? DUCT_LM_READ_PONG : 0u);
        DUCT_TRY(appendFilter(passNames[index], control, halo, false, false));
        readPong = !readPong;
    }
    DUCT_TRY(appendFilter("Lightmap encode",
                          DUCT_LM_ENCODE_DIRECTION | (readPong ? DUCT_LM_READ_PONG : 0u), halo,
                          false, false));
    DUCT_TRY(appendFilter("Lightmap dilate and pack", DUCT_LM_DILATE_AND_PACK, 0, false, true));
    return p.Readback(b, work);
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
    if (!p.filtering)
        p.rayScene.RecordSubmission(*submitted);
    p.workState = p.filtering ? ResourceState::CopySrc : ResourceState::ShaderWrite;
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
    if (p.filtering)
        p.denoiseExportNs += std::chrono::duration<double, std::nano>(
                                 std::chrono::steady_clock::now() - p.recordedAt)
                                 .count();
    double gpuNs = 0.0;
    if (!p.cancelled && p.readRows == 0 && p.timer.IsValid()) {
        const auto& limits = p.device.GetFeatureProfile().limits;
        std::array<std::uint64_t, 2> ticks{};
        DUCT_TRY_ASSIGN(const bool ready, p.device.ReadTimestamps(p.timer, 0, 2, ticks));
        if (ready)
            gpuNs = TimestampDeltaNs(ticks[0], ticks[1], limits.timestampValidBits,
                                     limits.timestampPeriodNs);
    }
    const auto block = p.block;
    if (p.ticket.IsValid()) {
        const auto started = std::chrono::steady_clock::now();
        p.filterGpuNs += gpuNs;
        const auto page = p.tileLayout.pitch * static_cast<std::size_t>(p.bandRows);
        std::vector<std::byte> bytes(p.cancelled ? 0 : page * 2);
        DUCT_TRY(p.gpu.FinishReadback(p.ticket, bytes));
        p.ticket = {};
        if (!p.cancelled) {
            if (p.readRows == 0)
                p.pixels.resize(16ULL * block.coreW * block.coreH);
            for (std::size_t half = 0; half < 2; ++half) {
                for (std::size_t row = 0; row < p.bandRows; ++row) {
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
                                            block.originY + block.coreY + p.readRows + row,
                                            channel % 4),
                                ErrorSubsystem::Rendering);
                            return Result<void>::Err(Error{*p.readbackError});
                        }
                    }
                    std::memcpy(p.pixels.data() +
                                    8ULL * (half * block.coreH + p.readRows + row) * block.coreW,
                                src, 8ULL * block.coreW);
                }
            }
            p.readRows += p.bandRows;
            p.blockComplete = p.readRows == block.coreH;
            if (p.blockComplete)
                ++p.completedWork;
        }
        p.readbackNs +=
            std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - started)
                .count();
    } else if (!p.cancelled) {
        p.traceNs += gpuNs;
        const auto work = std::uint64_t{p.batch} * p.traceCount;
        if (gpuNs > 0)
            p.texelPairNs = gpuNs / static_cast<double>(work);
        p.completedWork += work;
        ++p.traceDispatches;
        p.activeStart += p.traceCount;
        if (p.activeStart == p.activeCount) {
            p.activeStart = 0;
            p.start += p.batch;
        }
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
            .traceTexels = p.traceTexels,
            .traceDispatches = p.traceDispatches,
            .submittedFrames = p.submittedFrames,
            .traceNs = p.traceNs,
            .denoiseExportNs = p.denoiseExportNs,
            .filterGpuNs = p.filterGpuNs,
            .readbackNs = p.readbackNs};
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
