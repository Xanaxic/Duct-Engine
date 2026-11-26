#include "ray_bake_gpu_scene.h"

#include "render_runtime_instance.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <format>
#include <limits>

namespace duct::render_runtime {
namespace {

constexpr auto kSceneUsage = rhi::BufferUsage::Storage | rhi::BufferUsage::TransferDst;

constexpr auto kGpuAsInput =
    rhi::BufferUsage::AccelerationStructureBuildInput | rhi::BufferUsage::DeviceAddressable;
constexpr auto kGpuAsScratch =
    rhi::BufferUsage::AccelerationStructureScratch | rhi::BufferUsage::DeviceAddressable;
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
        core::ArtifactId key;
        std::vector<RayBakeGeometryRange> ranges;
        render::RayBuildMeshLease mesh;
        std::vector<rhi::AccelerationStructureTriangles> triangles;
        rhi::AccelerationStructureBuildSizes sizes;
        rhi::AccelerationStructureHandle blas;
    };
    std::vector<Bottom> bottoms;
    rhi::AccelerationStructureHandle tlas{};
    rhi::BufferHandle scratch{}, instances{};
    std::uint64_t scratchBytes = 0, instanceBytes = 0, tlasBytes = 0;
    std::uint32_t instanceCount = 0;
    std::size_t submittedBlas = 0;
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
    Hardware prepared;
    const auto& limits = device.GetFeatureProfile().limits;
    const auto alphaBytes = std::max<std::uint64_t>(sizeof(std::uint32_t), maskAlpha.size_bytes());
    DUCT_TRY(CheckMaskAlphaRange(alphaBytes, limits.maxStorageBufferRange));
    if (instances.size() > limits.maxAccelerationStructureInstanceCount ||
        instances.size() > 0xffffffU || packed.size_bytes() > limits.maxStorageBufferRange) {
        return Output::Err(ErrorCode::InvalidData,
                           "Hardware Lightmap exceeds the device instance or metadata limit",
                           ErrorSubsystem::Rendering);
    }

    std::vector<std::size_t> instanceToBlas;
    std::uint64_t blasBytes = 0;
    for (const auto& instance : instances) {
        auto found = std::ranges::find_if(prepared.bottoms, [&](const auto& entry) {
            return entry.key == instance.geometryKey && entry.ranges == instance.ranges;
        });
        instanceToBlas.push_back(static_cast<std::size_t>(found - prepared.bottoms.begin()));
        if (found != prepared.bottoms.end())
            continue;
        Hardware::Bottom bottom;
        bottom.key = instance.geometryKey;
        bottom.ranges = instance.ranges;
        DUCT_TRY_ASSIGN(bottom.mesh, renderer.AcquireRayBuildMesh(instance.mesh));
        for (const auto& range : instance.ranges) {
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
        if (bottom.sizes.resultBytes > std::numeric_limits<std::uint64_t>::max() - blasBytes)
            return Output::Err(ErrorCode::InvalidData, "Hardware Lightmap AS sizes overflow",
                               ErrorSubsystem::Rendering);
        blasBytes += bottom.sizes.resultBytes;
        prepared.scratchBytes = std::max(prepared.scratchBytes, bottom.sizes.scratchBytes);
        prepared.bottoms.push_back(std::move(bottom));
    }
    prepared.instanceCount = static_cast<std::uint32_t>(instances.size());
    prepared.instanceBytes =
        std::max<std::uint64_t>(1, instances.size()) * rhi::kAccelerationStructureInstanceBytes;
    // A TLAS prebuild query needs the instance count, not a native input address.
    DUCT_TRY_ASSIGN(const auto tlasSize, device.QueryAccelerationStructureBuildSizes(
                                             {.kind = rhi::AccelerationStructureKind::TopLevel,
                                              .flags = kAsFlags,
                                              .instances = {.count = prepared.instanceCount}}));
    prepared.tlasBytes = tlasSize.resultBytes;
    prepared.scratchBytes =
        std::max({std::uint64_t{1}, prepared.scratchBytes, tlasSize.scratchBytes}) +
        limits.minAccelerationStructureScratchOffsetAlignment - 1;
    std::uint64_t required = blasBytes;
    for (const auto size : {prepared.tlasBytes, prepared.scratchBytes, prepared.instanceBytes,
                            std::uint64_t{packed.size_bytes()}, workBytes, alphaBytes}) {
        if (size > std::numeric_limits<std::uint64_t>::max() - required)
            return Output::Err(ErrorCode::InvalidData,
                               "Hardware Lightmap allocation sizes overflow",
                               ErrorSubsystem::Rendering);
        required += size;
    }
    const auto available = RemainingDeviceLocal(device);
    if (available && required > *available) {
        return Output::Err(ErrorCode::OutOfGPUMemory,
                           std::format("Hardware Lightmap needs {} bytes ({} BLAS, {} TLAS, {} "
                                       "scratch) but only {} device-local bytes are available",
                                       required, blasBytes, prepared.tlasBytes,
                                       prepared.scratchBytes, *available),
                           ErrorSubsystem::Rendering);
    }

    DUCT_TRY_ASSIGN(auto scene, CreateStorage(gpu, packed, maskAlpha, RayBakeBackend::Hardware));
    scene->hardware_ = std::make_unique<Hardware>(std::move(prepared));
    auto& hw = *scene->hardware_;
    hw.stats = {.blasBytes = blasBytes,
                .tlasBytes = hw.tlasBytes,
                .scratchBytes = hw.scratchBytes,
                .uniqueBlas = hw.bottoms.size(),
                .instances = hw.instanceCount};
    if (limits.timestampQueries) {
        DUCT_TRY_ASSIGN(hw.timer, device.CreateTimestampQueryPool(
                                      {.count = 2, .debugName = "ray_bake_as_build"}));
    }
    for (auto& bottom : hw.bottoms) {
        DUCT_TRY_ASSIGN(bottom.blas,
                        device.CreateAccelerationStructure({.sizeBytes = bottom.sizes.resultBytes,
                                                            .buildFlags = kAsFlags,
                                                            .debugName = "ray_bake_blas"}));
    }
    DUCT_TRY_ASSIGN(hw.tlas, device.CreateAccelerationStructure(
                                 {.kind = rhi::AccelerationStructureKind::TopLevel,
                                  .sizeBytes = hw.tlasBytes,
                                  .buildFlags = kAsFlags,
                                  .debugName = "ray_bake_tlas"}));
    DUCT_TRY_ASSIGN(hw.scratch, gpu.CreateBuffer({.size = hw.scratchBytes,
                                                  .usage = kGpuAsScratch,
                                                  .debugName = "ray_bake_as_scratch"}));
    DUCT_TRY_ASSIGN(hw.instances, gpu.CreateBuffer({.size = hw.instanceBytes,
                                                    .usage = kGpuAsInput,
                                                    .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                                                    .debugName = "ray_bake_as_instances"}));
    std::vector<rhi::AccelerationStructureInstance> nativeInstances;
    nativeInstances.reserve(instances.size());
    for (std::uint32_t i = 0; i < hw.instanceCount; ++i) {
        nativeInstances.push_back({.objectToBake = instances[i].objectToBake,
                                   .instanceCustomIndex = i,
                                   .mask = instances[i].participation,
                                   .blas = hw.bottoms[instanceToBlas[i]].blas});
    }
    DUCT_TRY(device.WriteAccelerationStructureInstances(hw.instances, 0, nativeInstances));
    return Output::Ok(std::move(scene));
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

    auto& hw = *hardware_;
    DUCT_ASSERT(!hw.timingPending, "Previous AS build must retire before recording");
    const auto index = hw.submittedBlas;
    const bool top = index == hw.bottoms.size();
    const auto scratch = graph.ImportBuffer(
        "Ray bake scratch", hw.scratch,
        {.sizeBytes = hw.scratchBytes,
         .usage = kGpuAsScratch,
         .initialState = index == 0 ? State::Common : State::AccelerationStructureScratch,
         .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner});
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
    else
        hw.submittedTlas = true;
    hw.timingPending = true;
    lastUse_ = submitted;
}

auto RayBakeGpuScene::PollHardwareBuild() -> Result<bool> {
    if (!hardware_ || !hardware_->timingPending)
        return Result<bool>::Ok(true);
    auto& hw = *hardware_;
    auto& device = gpu_.GetDevice();
    if (!device.IsGpuProgressRetired(lastUse_->progress))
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
    for (auto* buffer : {&hw.instances, &hw.scratch}) {
        if (buffer->IsValid()) {
            DUCT_TRY(gpu_.RetireBuffer(*buffer, token));
            buffer->Reset();
        }
    }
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
    if (!lastUse_ || lastUse_->progress < submitted.progress)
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
            if (!device.IsGpuProgressRetired(token->progress))
                device.WaitIdle();
            DUCT_TRY(ReleaseBuildInputs(*token));
            // The processor retires its TLAS binding before giving the scene back.
            gpu_.CollectRetired();
            if (hardware_->timer.IsValid())
                device.DestroyTimestampQueryPool(hardware_->timer);
            device.DestroyAccelerationStructure(hardware_->tlas);
            for (const auto& bottom : hardware_->bottoms)
                device.DestroyAccelerationStructure(bottom.blas);
            hardware_.reset();
        }
        if (maskAlpha_.IsValid())
            DUCT_TRY(gpu_.RetireBuffer(maskAlpha_, *token));
        DUCT_TRY(gpu_.RetireBuffer(buffer_, *token));
    }
    buffer_.Reset();
    return Result<void>::Ok();
}

} // namespace duct::render_runtime
