#include "ray_bake_gpu_scene.h"

#include "render_runtime_instance.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <format>
#include <limits>
#include <unordered_map>

namespace duct::render_runtime {
namespace {

constexpr auto kSceneUsage = rhi::BufferUsage::Storage | rhi::BufferUsage::TransferDst;

constexpr auto kGpuAsInput =
    rhi::BufferUsage::AccelerationStructureBuildInput | rhi::BufferUsage::DeviceAddressable;
constexpr auto kAsFlags = rhi::AccelerationStructureBuildFlags::PreferFastTrace;

auto RemainingDeviceLocal(const rhi::Device& device) -> std::optional<std::uint64_t> {
    std::optional<std::uint64_t> available;
    for (const auto& heap : device.CaptureMemoryBudget().heaps) {
        if (!heap.budgetSupported || (heap.domain != rhi::GpuMemoryDomain::DeviceLocal &&
                                      heap.domain != rhi::GpuMemoryDomain::DeviceLocalHostVisible))
            continue;
        const auto headroom = heap.budgetBytes - std::min(heap.usageBytes, heap.budgetBytes);
        available = std::max(available.value_or(0), headroom);
    }
    return available;
}

auto CheckHardwareBudget(const rhi::Device& device, std::initializer_list<std::uint64_t> sizes)
    -> Result<void> {
    std::uint64_t required = 0;
    for (const auto bytes : sizes) {
        if (bytes > std::numeric_limits<std::uint64_t>::max() - required)
            return Result<void>::Err(ErrorCode::InvalidData, "Hardware ray bake sizes overflow",
                                     ErrorSubsystem::Rendering);
        required += bytes;
    }
    const auto available = RemainingDeviceLocal(device);
    if (available && required > *available)
        return Result<void>::Err(
            ErrorCode::OutOfGPUMemory,
            std::format("Hardware ray bake needs {} more bytes; {} device-local bytes available",
                        required, *available),
            ErrorSubsystem::Rendering);
    return Result<void>::Ok();
}

auto CheckMaskAlphaRange(std::uint64_t bytes, std::uint64_t storageLimit) -> Result<void> {
    if (bytes > storageLimit || bytes > std::numeric_limits<std::uint32_t>::max())
        return Result<void>::Err(
            ErrorCode::InvalidData,
            std::format("Ray bake MASK alpha requires {} bytes, maxStorageBufferRange={} bytes",
                        bytes, storageLimit),
            ErrorSubsystem::Rendering);
    return Result<void>::Ok();
}

} // namespace

struct RayBakeGpuScene::Hardware {
    struct Bottom {
        resource::Handle<resource::MeshResource> meshHandle;
        core::ArtifactId key;
        std::vector<RayBakeGeometryRange> ranges;
        render::RayBuildMeshLease mesh;
        std::vector<rhi::AccelerationStructureTriangles> triangles;
        rhi::AccelerationStructureBuildSizes sizes{};
        rhi::AccelerationStructureHandle blas{};
    };
    struct InstanceSpec {
        std::array<float, 12> objectToBake;
        std::uint8_t participation;
        std::size_t blasIndex;
    };
    explicit Hardware(Instance& renderer) : renderer(renderer) {}
    Instance& renderer;
    std::vector<Bottom> bottoms;
    std::vector<InstanceSpec> instanceSpecs;
    rhi::AccelerationStructureHandle tlas{};
    rhi::BufferHandle instances{};
    std::shared_ptr<const frame_graph::ScratchWorkspace> scratchWorkspace;
    std::uint64_t largestScratch = 0, tlasScratch = 0, instanceBytes = 0, tlasBytes = 0;
    std::uint64_t scratchPadding = 0;
    std::uint64_t workBytes = 0;
    std::uint32_t instanceCount = 0;
    std::size_t preparedBottoms = 0;
    std::size_t submittedBlas = 0;
    bool preparationFinalized = false;
    bool submittedTlas = false;
    bool timingPending = false;
    rhi::TimestampQueryPoolHandle timer{};
    RayBakeHardwareBuildStats stats{};
};

RayBakeGpuScene::RayBakeGpuScene(gpu_runtime::Runtime& gpu, std::uint64_t bytes)
    : gpu_(gpu), bytes_(bytes) {}

RayBakeGpuScene::~RayBakeGpuScene() {
    const auto result = Shutdown();
    if (result.IsErr())
        Fatal("RayBakeGpuScene", result.GetError());
}

auto RayBakeGpuScene::Create(gpu_runtime::Runtime& gpu, std::span<const BakeUint4> packed,
                             std::span<const std::uint32_t> maskAlpha)
    -> Result<std::unique_ptr<RayBakeGpuScene>> {
    DUCT_TRY(
        CheckMaskAlphaRange(std::max<std::uint64_t>(sizeof(std::uint32_t), maskAlpha.size_bytes()),
                            gpu.GetDevice().GetFeatureProfile().limits.maxStorageBufferRange));
    return CreateStorage(gpu, packed, maskAlpha, RayBakeBackend::Software);
}

auto RayBakeGpuScene::CreateStorage(gpu_runtime::Runtime& gpu, std::span<const BakeUint4> packed,
                                    std::span<const std::uint32_t> maskAlpha,
                                    RayBakeBackend backend)
    -> Result<std::unique_ptr<RayBakeGpuScene>> {
    if (packed.size_bytes() < sizeof(SceneHeader))
        return Result<std::unique_ptr<RayBakeGpuScene>>::Err(ErrorCode::InvalidData,
                                                             "Missing packed ray bake scene header",
                                                             ErrorSubsystem::Rendering);

    const auto [nodeOffset, nodes, triangleOffset, triangles] = packed.front();
    const std::uint64_t bytes = std::uint64_t{packed.size()} * sizeof(BakeUint4);
    const auto& device = gpu.GetDevice();
    const auto deviceLimit = device.GetFeatureProfile().limits.maxStorageBufferRange;
    constexpr std::array<std::uint32_t, 1> placeholder{};
    if (maskAlpha.empty())
        maskAlpha = placeholder;
    const auto alphaBytes = maskAlpha.size_bytes();
    constexpr auto addressLimit =
        std::uint64_t{std::numeric_limits<std::uint32_t>::max()} * sizeof(BakeUint4);
    const auto details = [&] {
        if (backend == RayBakeBackend::Hardware)
            return std::format("hardware metadata={} bytes, maxStorageBufferRange={} bytes", bytes,
                               deviceLimit);
        return std::format(
            "triangles={}, nodes={}, required={} bytes, maxStorageBufferRange={} bytes", triangles,
            nodes, bytes, deviceLimit);
    };
    if (bytes > std::min(deviceLimit, addressLimit))
        return Result<std::unique_ptr<RayBakeGpuScene>>::Err(
            ErrorCode::InvalidData,
            "Ray bake scene exceeds the single storage-buffer limit: " + details(),
            ErrorSubsystem::Rendering);
    if (backend == RayBakeBackend::Software &&
        (std::uint64_t{nodeOffset} * sizeof(BakeUint4) + std::uint64_t{nodes} * sizeof(GpuBvhNode) >
             bytes ||
         std::uint64_t{triangleOffset} * sizeof(BakeUint4) +
                 std::uint64_t{triangles} * sizeof(GpuBakeTriangle) >
             bytes))
        return Result<std::unique_ptr<RayBakeGpuScene>>::Err(
            ErrorCode::InvalidData, "Packed ray bake geometry exceeds its buffer: " + details(),
            ErrorSubsystem::Rendering);

    const auto available = RemainingDeviceLocal(device);
    if (available && bytes + alphaBytes > *available)
        return Result<std::unique_ptr<RayBakeGpuScene>>::Err(
            ErrorCode::OutOfGPUMemory,
            std::format("Ray bake scene exceeds remaining device-local budget ({} bytes): {}, "
                        "MASK alpha={} bytes",
                        *available, details(), alphaBytes),
            ErrorSubsystem::Rendering);

    auto scene = std::unique_ptr<RayBakeGpuScene>(new RayBakeGpuScene(gpu, bytes));
    DUCT_TRY_ASSIGN(
        scene->buffer_,
        gpu.CreateBuffer({.size = bytes, .usage = kSceneUsage, .debugName = "ray_bake_scene"}),
        details());
    scene->maskAlphaBytes_ = alphaBytes;
    DUCT_TRY_ASSIGN(scene->maskAlpha_, gpu.CreateBuffer({.size = alphaBytes,
                                                         .usage = kSceneUsage,
                                                         .debugName = "ray_bake_mask_alpha"}));
    DUCT_TRY_ASSIGN(auto uploads, gpu.BeginUploadBatch("ray bake scene"));
    DUCT_TRY(gpu.QueueUpload(uploads, {.dst = scene->buffer_,
                                       .data = std::as_bytes(packed),
                                       .debugName = "ray_bake_scene"}),
             details());
    DUCT_TRY(gpu.QueueUpload(uploads, {.dst = scene->maskAlpha_,
                                       .data = std::as_bytes(maskAlpha),
                                       .debugName = "ray_bake_mask_alpha"}));
    DUCT_TRY_ASSIGN([[maybe_unused]] const auto completed, gpu.SubmitUploadBatch(uploads));
    DUCT_TRY(gpu.ConsumeUploadBatch(uploads));
    ++scene->maskAlphaUploads_;
    return Result<std::unique_ptr<RayBakeGpuScene>>::Ok(std::move(scene));
}

auto RayBakeGpuScene::CreateHardware(gpu_runtime::Runtime& gpu, Instance& renderer,
                                     std::span<const BakeUint4> packed,
                                     std::span<const RayBakeHardwareInstance> instances,
                                     std::uint64_t workBytes,
                                     std::span<const std::uint32_t> maskAlpha)
    -> Result<std::unique_ptr<RayBakeGpuScene>> {
    using Output = Result<std::unique_ptr<RayBakeGpuScene>>;
    auto& device = gpu.GetDevice();
    if (!device.GetFeatureProfile().supportsInlineRayQuery)
        return Output::Err(ErrorCode::InvalidData, "Hardware Lightmap requires inline ray query",
                           ErrorSubsystem::Rendering);
    const auto& limits = device.GetFeatureProfile().limits;
    const auto alphaBytes = std::max<std::uint64_t>(sizeof(std::uint32_t), maskAlpha.size_bytes());
    DUCT_TRY(CheckMaskAlphaRange(alphaBytes, limits.maxStorageBufferRange));
    if (instances.size() > limits.maxAccelerationStructureInstanceCount ||
        instances.size() > 0xffffffU || packed.size_bytes() > limits.maxStorageBufferRange) {
        return Output::Err(ErrorCode::InvalidData,
                           "Hardware Lightmap exceeds the device instance or metadata limit",
                           ErrorSubsystem::Rendering);
    }

    auto prepared = std::make_unique<Hardware>(renderer);
    prepared->instanceSpecs.reserve(instances.size());
    std::unordered_multimap<std::size_t, std::size_t> byGeometry;
    byGeometry.reserve(instances.size());
    for (const auto& instance : instances) {
        auto hash = core::ArtifactIdHash{}(instance.geometryKey);
        const auto mix = [&](std::uint32_t value) {
            hash ^= value + std::size_t{0x9e3779b9U} + (hash << 6U) + (hash >> 2U);
        };
        for (const auto& range : instance.ranges) {
            mix(range.indexOffset);
            mix(range.indexCount);
        }
        const auto [first, last] = byGeometry.equal_range(hash);
        const auto found = std::find_if(first, last, [&](const auto& pair) {
            const auto& bottom = prepared->bottoms[pair.second];
            return bottom.key == instance.geometryKey && bottom.ranges == instance.ranges;
        });
        auto index = prepared->bottoms.size();
        if (found == last) {
            prepared->bottoms.push_back({.meshHandle = instance.mesh,
                                         .key = instance.geometryKey,
                                         .ranges = instance.ranges});
            byGeometry.emplace(hash, index);
        } else {
            index = found->second;
        }
        prepared->instanceSpecs.push_back({instance.objectToBake, instance.participation, index});
    }

    prepared->instanceCount = static_cast<std::uint32_t>(instances.size());
    prepared->instanceBytes =
        std::max<std::uint64_t>(1, instances.size()) * rhi::kAccelerationStructureInstanceBytes;
    // A TLAS prebuild query needs the instance count, not a native input address.
    DUCT_TRY_ASSIGN(const auto tlasSize, device.QueryAccelerationStructureBuildSizes(
                                             {.kind = rhi::AccelerationStructureKind::TopLevel,
                                              .flags = kAsFlags,
                                              .instances = {.count = prepared->instanceCount}}));
    prepared->tlasBytes = tlasSize.resultBytes;
    prepared->tlasScratch = tlasSize.scratchBytes;
    prepared->largestScratch = tlasSize.scratchBytes;
    if (device.GetBackend() == rhi::Backend::Vulkan)
        prepared->scratchPadding = limits.minAccelerationStructureScratchOffsetAlignment - 1;
    prepared->workBytes = workBytes;
    DUCT_TRY(CheckHardwareBudget(
        device, {prepared->tlasBytes, packed.size_bytes(), workBytes, alphaBytes}));

    DUCT_TRY_ASSIGN(auto scene, CreateStorage(gpu, packed, maskAlpha, RayBakeBackend::Hardware));
    scene->hardware_ = std::move(prepared);
    auto& hw = *scene->hardware_;
    hw.stats = {
        .tlasBytes = hw.tlasBytes, .uniqueBlas = hw.bottoms.size(), .instances = hw.instanceCount};
    if (limits.timestampQueries) {
        DUCT_TRY_ASSIGN(hw.timer, device.CreateTimestampQueryPool(
                                      {.count = 2, .debugName = "ray_bake_as_build"}));
    }
    DUCT_TRY_ASSIGN(hw.tlas, device.CreateAccelerationStructure(
                                 {.kind = rhi::AccelerationStructureKind::TopLevel,
                                  .sizeBytes = hw.tlasBytes,
                                  .buildFlags = kAsFlags,
                                  .debugName = "ray_bake_tlas"}));
    return Output::Ok(std::move(scene));
}

auto RayBakeGpuScene::IsHardwarePrepared() const noexcept -> bool {
    return !hardware_ || hardware_->preparationFinalized;
}

auto RayBakeGpuScene::PrepareHardwareStep(std::size_t maxBottoms, std::uint64_t maxUploadBytes)
    -> Result<bool> {
    if (IsHardwarePrepared())
        return Result<bool>::Ok(true);

    auto& hw = *hardware_;
    auto& device = gpu_.GetDevice();
    const auto uploadBefore = gpu_.CaptureUploadSubmissionDiagnostics().stagingCopyBytes;
    const auto first = hw.preparedBottoms;
    while (hw.preparedBottoms < hw.bottoms.size()) {
        auto& bottom = hw.bottoms[hw.preparedBottoms];
        DUCT_TRY_ASSIGN(bottom.mesh, hw.renderer.AcquireRayBuildMesh(bottom.meshHandle));
        bottom.triangles.reserve(bottom.ranges.size());
        for (const auto& range : bottom.ranges) {
            bottom.triangles.push_back({.vertices = bottom.mesh->vertices,
                                        .positionOffset = bottom.mesh->positionOffset,
                                        .vertexCount = bottom.mesh->vertexCount,
                                        .vertexStride = bottom.mesh->vertexStride,
                                        .indices = bottom.mesh->indices,
                                        .indexOffset = std::uint64_t{range.indexOffset} * 4,
                                        .indexCount = range.indexCount});
        }
        DUCT_TRY_ASSIGN(bottom.sizes, device.QueryAccelerationStructureBuildSizes(
                                          {.flags = kAsFlags, .triangles = bottom.triangles}));
        if (bottom.sizes.resultBytes >
            std::numeric_limits<std::uint64_t>::max() - hw.stats.blasBytes)
            return Result<bool>::Err(ErrorCode::InvalidData,
                                     "Hardware ray bake BLAS sizes overflow",
                                     ErrorSubsystem::Rendering);
        DUCT_TRY(CheckHardwareBudget(device, {bottom.sizes.resultBytes, hw.workBytes}));
        DUCT_TRY_ASSIGN(bottom.blas,
                        device.CreateAccelerationStructure({.sizeBytes = bottom.sizes.resultBytes,
                                                            .buildFlags = kAsFlags,
                                                            .debugName = "ray_bake_blas"}));
        hw.stats.blasBytes += bottom.sizes.resultBytes;
        hw.largestScratch = std::max(hw.largestScratch, bottom.sizes.scratchBytes);
        ++hw.preparedBottoms;
        const auto uploaded =
            gpu_.CaptureUploadSubmissionDiagnostics().stagingCopyBytes - uploadBefore;
        if (hw.preparedBottoms < hw.bottoms.size() &&
            (hw.preparedBottoms - first >= maxBottoms ||
             (uploaded > 0 && uploaded >= maxUploadBytes)))
            return Result<bool>::Ok(false);
    }

    if (hw.largestScratch > (std::numeric_limits<std::uint64_t>::max)() - hw.scratchPadding)
        return Result<bool>::Err(ErrorCode::InvalidData, "Hardware ray bake scratch size overflow",
                                 ErrorSubsystem::Rendering);
    const auto workspaceBytes = hw.largestScratch ? hw.largestScratch + hw.scratchPadding : 1;
    hw.scratchWorkspace = std::make_shared<const frame_graph::ScratchWorkspace>(workspaceBytes);
    hw.stats.scratchBytes = hw.largestScratch;
    hw.preparationFinalized = true;
    return Result<bool>::Ok(true);
}

auto RayBakeGpuScene::HardwareTlas() const noexcept -> rhi::AccelerationStructureHandle {
    return hardware_ ? hardware_->tlas : rhi::AccelerationStructureHandle{};
}

auto RayBakeGpuScene::AppendHardwareBuild(frame_graph::Builder& graph) -> Result<bool> {
    namespace fg = frame_graph;
    using State = rhi::ResourceState;
    constexpr auto queue = fg::FrameQueueIntent::Graphics;
    constexpr auto buildStage = fg::FrameAccessStage::AccelerationStructureBuild;
    if (!hardware_ || hardware_->submittedTlas)
        return Result<bool>::Ok(false);
    if (!IsHardwarePrepared())
        return Result<bool>::Err(ErrorCode::InvalidState, "Hardware ray bake is still preparing",
                                 ErrorSubsystem::Rendering);

    auto& hw = *hardware_;
    DUCT_ASSERT(!hw.timingPending, "Previous AS build must retire before recording");
    const auto index = hw.submittedBlas;
    const bool top = index == hw.bottoms.size();
    if (top && !hw.instances.IsValid()) {
        DUCT_TRY_ASSIGN(hw.instances, gpu_.CreateBuffer({.size = hw.instanceBytes,
                                                         .usage = kGpuAsInput,
                                                         .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                                                         .debugName = "ray_bake_as_instances"}));
        std::vector<rhi::AccelerationStructureInstance> nativeInstances;
        nativeInstances.reserve(hw.instanceCount);
        for (std::uint32_t i = 0; i < hw.instanceCount; ++i) {
            const auto& spec = hw.instanceSpecs[i];
            nativeInstances.push_back({.objectToBake = spec.objectToBake,
                                       .instanceCustomIndex = i,
                                       .mask = spec.participation,
                                       .blas = hw.bottoms[spec.blasIndex].blas});
        }
        DUCT_TRY(
            gpu_.GetDevice().WriteAccelerationStructureInstances(hw.instances, 0, nativeInstances));
        std::vector<Hardware::InstanceSpec>{}.swap(hw.instanceSpecs);
    }
    const auto requested = top ? hw.tlasScratch : hw.bottoms[index].sizes.scratchBytes;
    DUCT_TRY_ASSIGN(
        const auto scratch,
        graph.CreateScratchBuffer({.sizeBytes = requested ? requested + hw.scratchPadding : 1,
                                   .debugName = "ray_bake_as_scratch",
                                   .workspace = hw.scratchWorkspace}));
    DUCT_TRY_ASSIGN(const auto as,
                    graph.ImportAccelerationStructure(
                        top ? "Ray bake TLAS" : "Ray bake BLAS",
                        top ? hw.tlas : hw.bottoms[index].blas,
                        {.sizeBytes = top ? hw.tlasBytes : hw.bottoms[index].sizes.resultBytes}));
    const auto instanceInput =
        top ? graph.ImportBuffer(
                  "Ray bake instances", hw.instances,
                  {.sizeBytes = hw.instanceBytes,
                   .usage = kGpuAsInput,
                   .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                   .initialState = State::Common,
                   .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner})
            : fg::kInvalidResourceHandle;
    DUCT_TRY(graph.BeginPass(
        top ? "Ray bake TLAS build" : "Ray bake BLAS build", fg::PassType::Compute,
        [this, index, top, as, scratch, instanceInput](fg::ExecuteContext& ctx) -> Result<void> {
            auto& hardware = *hardware_;
            DUCT_TRY_ASSIGN(const auto result,
                            ctx.ResolveAccelerationStructure(as, fg::FrameAccessIntent::Write));
            DUCT_TRY_ASSIGN(const auto work,
                            ctx.ResolveBuffer(scratch, fg::FrameAccessIntent::Write));
            rhi::AccelerationStructureBuildInputs inputs{.flags = kAsFlags};
            if (top) {
                DUCT_TRY_ASSIGN(const auto source,
                                ctx.ResolveBuffer(instanceInput, fg::FrameAccessIntent::Read));
                inputs.kind = rhi::AccelerationStructureKind::TopLevel;
                inputs.instances = {.buffer = source, .count = hardware.instanceCount};
            } else {
                inputs.triangles = hardware.bottoms[index].triangles;
            }
            auto& cmd = ctx.commandList;
            if (hardware.timer.IsValid()) {
                DUCT_TRY(cmd.ResetTimestamps(hardware.timer, 0, 2));
                DUCT_TRY(cmd.WriteTimestamp(hardware.timer, 0));
            }
            DUCT_TRY(cmd.BuildAccelerationStructure(
                {.inputs = inputs, .result = result, .scratch = work}));
            if (hardware.timer.IsValid()) {
                DUCT_TRY(cmd.WriteTimestamp(hardware.timer, 1));
                DUCT_TRY(cmd.ResolveTimestamps(hardware.timer, 0, 2));
            }
            return Result<void>::Ok();
        },
        {.hasSideEffects = true}));
    if (top) {
        DUCT_TRY(graph.Read(instanceInput, State::AccelerationStructureBuildInputRead, buildStage,
                            queue));
        for (const auto& bottom : hw.bottoms) {
            DUCT_TRY_ASSIGN(const auto blas,
                            graph.ImportAccelerationStructure(
                                "Ray bake BLAS", bottom.blas,
                                {.sizeBytes = bottom.sizes.resultBytes,
                                 .initialState = State::AccelerationStructureBuild}));
            DUCT_TRY(graph.ReadAccelerationStructure(blas, buildStage, queue));
        }
    } else {
        const auto importMesh = [&](rhi::BufferHandle handle) -> Result<fg::ResourceHandle> {
            for (const auto& record : graph.GetResourceDeclarations())
                if (record.buffer == handle)
                    return Result<fg::ResourceHandle>::Ok(record.handle);
            DUCT_TRY_ASSIGN(const auto info, gpu_.GetDevice().GetBufferInfo(handle));
            return Result<fg::ResourceHandle>::Ok(graph.ImportBuffer(
                "Ray bake resident geometry", handle,
                {.sizeBytes = info.size,
                 .usage = info.usage,
                 .initialState = State::Common,
                 .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                 .finalState = State::Common}));
        };
        const auto& mesh = *hw.bottoms[index].mesh;
        DUCT_TRY_ASSIGN(const auto vb, importMesh(mesh.vertices));
        DUCT_TRY_ASSIGN(const auto ib, importMesh(mesh.indices));
        DUCT_TRY(graph.Read(vb, State::AccelerationStructureBuildInputRead, buildStage, queue));
        DUCT_TRY(graph.Read(ib, State::AccelerationStructureBuildInputRead, buildStage, queue));
    }
    DUCT_TRY(graph.BuildAccelerationStructure(as, scratch, queue));
    return Result<bool>::Ok(true);
}

void RayBakeGpuScene::RecordBuildSubmission(rhi::GpuRetirementToken submitted) noexcept {
    DUCT_ASSERT(hardware_ && !hardware_->submittedTlas && !hardware_->timingPending,
                "No AS build can be submitted in this state");
    auto& hw = *hardware_;
    if (hw.submittedBlas < hw.bottoms.size())
        ++hw.submittedBlas;
    else {
        hw.submittedTlas = true;
        // The native workspace may retire as soon as the TLAS build frontier completes.
        hw.scratchWorkspace.reset();
    }
    hw.timingPending = true;
    lastUse_ = submitted;
}

auto RayBakeGpuScene::PollHardwareBuild() -> Result<bool> {
    if (!hardware_ || !hardware_->timingPending)
        return Result<bool>::Ok(true);
    auto& hw = *hardware_;
    auto& device = gpu_.GetDevice();
    if (!device.IsFrontierRetired(lastUse_->frontier))
        return Result<bool>::Ok(false);
    if (hw.timer.IsValid()) {
        std::array<std::uint64_t, 2> ticks{};
        DUCT_TRY_ASSIGN(const bool ready, device.ReadTimestamps(hw.timer, 0, 2, ticks));
        const auto& limits = device.GetFeatureProfile().limits;
        if (ready) {
            const auto ns = rhi::TimestampDeltaNs(ticks[0], ticks[1], limits.timestampValidBits,
                                                  limits.timestampPeriodNs);
            if (hw.submittedTlas)
                hw.stats.tlasNs = ns;
            else {
                hw.stats.blasNs += ns;
                hw.stats.maxBlasNs = std::max(hw.stats.maxBlasNs, ns);
            }
        }
    }
    if (hw.submittedTlas)
        DUCT_TRY(ReleaseBuildInputs(*lastUse_));
    hw.timingPending = false;
    return Result<bool>::Ok(true);
}

auto RayBakeGpuScene::HardwareBuildStats() const noexcept -> RayBakeHardwareBuildStats {
    return hardware_ ? hardware_->stats : RayBakeHardwareBuildStats{};
}

auto RayBakeGpuScene::ImportHardwareTrace(frame_graph::Builder& graph) const
    -> Result<frame_graph::ResourceHandle> {
    namespace fg = frame_graph;
    using State = rhi::ResourceState;
    if (!hardware_)
        return Result<fg::ResourceHandle>::Ok(fg::kInvalidResourceHandle);
    DUCT_ASSERT(hardware_->submittedTlas && !hardware_->timingPending,
                "TLAS must be ready before tracing");
    return graph.ImportAccelerationStructure(
        "Ray bake TLAS", hardware_->tlas,
        {.sizeBytes = hardware_->tlasBytes,
         .initialState =
             traceUsed_ ? State::AccelerationStructureRead : State::AccelerationStructureBuild,
         .initialReadStages =
             traceUsed_ ? rhi::ShaderStageMask::Compute : rhi::ShaderStageMask::None});
}

auto RayBakeGpuScene::ReleaseBuildInputs(rhi::GpuRetirementToken token) -> Result<void> {
    if (!hardware_)
        return Result<void>::Ok();
    auto& hw = *hardware_;
    if (hw.instances.IsValid()) {
        DUCT_TRY(gpu_.RetireBuffer(hw.instances, token));
        hw.instances.Reset();
    }
    hw.scratchWorkspace.reset();
    for (auto& bottom : hw.bottoms)
        bottom.mesh.reset();
    return Result<void>::Ok();
}

auto RayBakeGpuScene::Import(frame_graph::Builder& graph) const -> frame_graph::ResourceHandle {
    for (const auto& resource : graph.GetResourceDeclarations())
        if (resource.kind == frame_graph::ResourceKind::ImportedBuffer &&
            resource.buffer == buffer_)
            return resource.handle;
    return graph.ImportBuffer(
        "Ray bake scene", buffer_,
        {.sizeBytes = bytes_,
         .usage = kSceneUsage,
         .initialState = traceUsed_ ? rhi::ResourceState::ShaderWrite : rhi::ResourceState::Common,
         .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner});
}

auto RayBakeGpuScene::ImportMaskAlpha(frame_graph::Builder& graph) const
    -> frame_graph::ResourceHandle {
    return graph.ImportBuffer(
        "Ray bake MASK alpha", maskAlpha_,
        {.sizeBytes = maskAlphaBytes_,
         .usage = kSceneUsage,
         .initialState = traceUsed_ ? rhi::ResourceState::ShaderRead : rhi::ResourceState::Common,
         .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
         .initialShaderReadStages =
             traceUsed_ ? rhi::ShaderStageMask::Compute : rhi::ShaderStageMask::None});
}

auto RayBakeGpuScene::TraceLayout() const noexcept -> std::span<const rhi::BindGroupLayoutEntry> {
    using enum rhi::BindingType;
    constexpr auto stage = rhi::ShaderStageMask::Compute;
    static constexpr std::array bindings{
        rhi::BindGroupLayoutEntry{.binding = 0, .type = StorageBuffer, .stages = stage},
        rhi::BindGroupLayoutEntry{.binding = 1, .type = StorageBuffer, .stages = stage},
        rhi::BindGroupLayoutEntry{.binding = 3, .type = ReadOnlyStorageBuffer, .stages = stage},
        rhi::BindGroupLayoutEntry{.binding = 2, .type = AccelerationStructure, .stages = stage}};
    return std::span{bindings}.first(hardware_ ? 4 : 3);
}

auto RayBakeGpuScene::BindTrace(rhi::BindGroupHandle group, rhi::BufferHandle work,
                                std::uint64_t workBytes) -> Result<void> {
    using enum rhi::BindingType;
    const std::array writes{
        rhi::BindGroupWrite{.bindGroup = group,
                            .binding = 0,
                            .type = StorageBuffer,
                            .buffer = {.buffer = buffer_, .range = bytes_, .stride = 16}},
        rhi::BindGroupWrite{.bindGroup = group,
                            .binding = 1,
                            .type = StorageBuffer,
                            .buffer = {.buffer = work, .range = workBytes, .stride = 16}},
        rhi::BindGroupWrite{
            .bindGroup = group,
            .binding = 3,
            .type = ReadOnlyStorageBuffer,
            .buffer = {.buffer = maskAlpha_, .range = maskAlphaBytes_, .stride = 4}},
        rhi::BindGroupWrite{.bindGroup = group,
                            .binding = 2,
                            .type = AccelerationStructure,
                            .accelerationStructure = HardwareTlas()}};
    return gpu_.UpdateBindGroup(std::span{writes}.first(TraceLayout().size()));
}

auto RayBakeGpuScene::ImportTrace(frame_graph::Builder& graph) const -> Result<TraceResources> {
    DUCT_TRY_ASSIGN(const auto tlas, ImportHardwareTrace(graph));
    return Result<TraceResources>::Ok({Import(graph), ImportMaskAlpha(graph), tlas});
}

auto RayBakeGpuScene::ReadTrace(frame_graph::Builder& graph, const TraceResources& trace) const
    -> Result<void> {
    namespace fg = frame_graph;
    // The shader ABI keeps sceneData as a UAV; alpha is an SRV on both backends.
    DUCT_TRY(graph.ReadWriteStorage(trace.scene));
    DUCT_TRY(graph.Read(trace.alpha, rhi::ResourceState::ShaderRead,
                        fg::FrameAccessStage::ComputeShader, fg::FrameQueueIntent::Compute));
    if (trace.tlas != fg::kInvalidResourceHandle)
        DUCT_TRY(graph.ReadAccelerationStructure(trace.tlas, fg::FrameAccessStage::ComputeShader,
                                                 fg::FrameQueueIntent::Graphics));
    return Result<void>::Ok();
}

void RayBakeGpuScene::RecordSubmission(rhi::GpuRetirementToken submitted) noexcept {
    if (lastUse_)
        lastUse_->Include(submitted);
    else
        lastUse_ = submitted;
    traceUsed_ = true;
}

void RayBakeGpuScene::NotifyUntrackableSubmission() noexcept {
    untrackable_ = true;
}

auto RayBakeGpuScene::Shutdown() -> Result<void> {
    if (!buffer_.IsValid())
        return Result<void>::Ok();
    auto& device = gpu_.GetDevice();
    if (!device.IsDeviceLost()) {
        if (untrackable_)
            device.WaitIdle();
        auto token = lastUse_;
        if (!token) {
            DUCT_TRY_ASSIGN(token, device.IssueCompletedRetirementToken(
                                       rhi::GpuQueueClass::Graphics, "ray_bake_scene_unused"));
        }
        if (hardware_) {
            if (!device.IsFrontierRetired(token->frontier))
                device.WaitIdle();
            DUCT_TRY(ReleaseBuildInputs(*token));
            // The processor retires its TLAS binding before giving the scene back.
            gpu_.CollectRetired();
            if (hardware_->timer.IsValid())
                device.DestroyTimestampQueryPool(hardware_->timer);
            if (hardware_->tlas.IsValid())
                device.DestroyAccelerationStructure(hardware_->tlas);
            for (const auto& bottom : hardware_->bottoms)
                if (bottom.blas.IsValid())
                    device.DestroyAccelerationStructure(bottom.blas);
        }
        if (maskAlpha_.IsValid())
            DUCT_TRY(gpu_.RetireBuffer(maskAlpha_, *token));
        DUCT_TRY(gpu_.RetireBuffer(buffer_, *token));
    }
    hardware_.reset();
    buffer_.Reset();
    return Result<void>::Ok();
}

} // namespace duct::render_runtime
