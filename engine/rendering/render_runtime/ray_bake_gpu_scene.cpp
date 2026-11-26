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
    bool submitted = false;
    std::optional<rhi::GpuRetirementToken> builtAt;
};

RayBakeGpuScene::RayBakeGpuScene(gpu_runtime::Runtime& gpu, std::uint64_t bytes)
    : gpu_(gpu), bytes_(bytes) {}

RayBakeGpuScene::~RayBakeGpuScene() {
    const auto result = Shutdown();
    if (result.IsErr())
        Fatal("RayBakeGpuScene", result.GetError());
}

auto RayBakeGpuScene::Create(gpu_runtime::Runtime& gpu, std::span<const BakeUint4> packed)
    -> Result<std::unique_ptr<RayBakeGpuScene>> {
    return CreateStorage(gpu, packed, RayBakeBackend::Software);
}

auto RayBakeGpuScene::CreateStorage(gpu_runtime::Runtime& gpu, std::span<const BakeUint4> packed,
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
    if (available && bytes > *available)
        return Result<std::unique_ptr<RayBakeGpuScene>>::Err(
            ErrorCode::OutOfGPUMemory,
            std::format("Ray bake scene exceeds remaining device-local budget ({} bytes): {}",
                        *available, details()),
            ErrorSubsystem::Rendering);

    auto scene = std::unique_ptr<RayBakeGpuScene>(new RayBakeGpuScene(gpu, bytes));
    DUCT_TRY_ASSIGN(
        scene->buffer_,
        gpu.CreateBuffer({.size = bytes, .usage = kSceneUsage, .debugName = "ray_bake_scene"}),
        details());
    DUCT_TRY_ASSIGN(
        const auto upload,
        gpu.UploadBuffer(
            {.dst = scene->buffer_, .data = std::as_bytes(packed), .debugName = "ray_bake_scene"}),
        details());
    DUCT_TRY(gpu.ConsumeUpload(upload));
    return Result<std::unique_ptr<RayBakeGpuScene>>::Ok(std::move(scene));
}

auto RayBakeGpuScene::CreateHardware(gpu_runtime::Runtime& gpu, Instance& renderer,
                                     std::span<const BakeUint4> packed,
                                     std::span<const RayBakeHardwareInstance> instances,
                                     std::uint64_t workBytes)
    -> Result<std::unique_ptr<RayBakeGpuScene>> {
    using Output = Result<std::unique_ptr<RayBakeGpuScene>>;
    auto& device = gpu.GetDevice();
    if (!device.GetFeatureProfile().supportsInlineRayQuery)
        return Output::Err(ErrorCode::InvalidData, "Hardware Lightmap requires inline ray query",
                           ErrorSubsystem::Rendering);
    Hardware prepared;
    const auto& limits = device.GetFeatureProfile().limits;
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
                            std::uint64_t{packed.size_bytes()}, workBytes}) {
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

    DUCT_TRY_ASSIGN(auto scene, CreateStorage(gpu, packed, RayBakeBackend::Hardware));
    scene->hardware_ = std::make_unique<Hardware>(std::move(prepared));
    auto& hw = *scene->hardware_;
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
                                   .blas = hw.bottoms[instanceToBlas[i]].blas});
    }
    DUCT_TRY(device.WriteAccelerationStructureInstances(hw.instances, 0, nativeInstances));
    return Output::Ok(std::move(scene));
}

auto RayBakeGpuScene::HardwareTlas() const noexcept -> rhi::AccelerationStructureHandle {
    return hardware_ ? hardware_->tlas : rhi::AccelerationStructureHandle{};
}

auto RayBakeGpuScene::AppendHardwareBuild(frame_graph::Builder& graph)
    -> Result<frame_graph::ResourceHandle> {
    namespace fg = frame_graph;
    using State = rhi::ResourceState;
    constexpr auto queue = fg::FrameQueueIntent::Graphics;
    constexpr auto buildStage = fg::FrameAccessStage::AccelerationStructureBuild;
    if (!hardware_)
        return Result<fg::ResourceHandle>::Ok(fg::kInvalidResourceHandle);
    auto& hw = *hardware_;
    DUCT_TRY_ASSIGN(
        const auto tlas,
        graph.ImportAccelerationStructure(
            "Ray bake TLAS", hw.tlas,
            {.sizeBytes = hw.tlasBytes,
             .initialState = hw.submitted ? State::AccelerationStructureRead : State::Undefined,
             .initialReadStages =
                 hw.submitted ? rhi::ShaderStageMask::Compute : rhi::ShaderStageMask::None}));
    if (hw.submitted) {
        if (hw.builtAt && gpu_.GetDevice().IsGpuProgressRetired(hw.builtAt->progress))
            DUCT_TRY(ReleaseBuildInputs(*hw.builtAt));
        return Result<fg::ResourceHandle>::Ok(tlas);
    }

    const auto scratch =
        graph.ImportBuffer("Ray bake scratch", hw.scratch,
                           {.sizeBytes = hw.scratchBytes,
                            .usage = kGpuAsScratch,
                            .initialState = State::Common,
                            .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner});
    std::vector<fg::ResourceHandle> blases;
    const auto importMesh = [&](rhi::BufferHandle handle) -> Result<fg::ResourceHandle> {
        for (const auto& record : graph.GetResourceDeclarations())
            if (record.buffer == handle)
                return Result<fg::ResourceHandle>::Ok(record.handle);
        DUCT_TRY_ASSIGN(const auto info, gpu_.GetDevice().GetBufferInfo(handle));
        return Result<fg::ResourceHandle>::Ok(
            graph.ImportBuffer("Ray bake resident geometry", handle,
                               {.sizeBytes = info.size,
                                .usage = info.usage,
                                .initialState = State::Common,
                                .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                                .finalState = State::Common}));
    };
    for (std::size_t i = 0; i < hw.bottoms.size(); ++i) {
        const auto& bottom = hw.bottoms[i];
        DUCT_TRY_ASSIGN(const auto blas,
                        graph.ImportAccelerationStructure("Ray bake BLAS", bottom.blas,
                                                          {.sizeBytes = bottom.sizes.resultBytes}));
        blases.push_back(blas);
        DUCT_TRY_ASSIGN(const auto vb, importMesh(bottom.mesh->vertices));
        DUCT_TRY_ASSIGN(const auto ib, importMesh(bottom.mesh->indices));
        DUCT_TRY(graph.BeginPass(
            std::format("Ray bake BLAS build {}", i), fg::PassType::Compute,
            [this, i, blas, scratch](fg::ExecuteContext& ctx) -> Result<void> {
                DUCT_TRY_ASSIGN(const auto result, ctx.ResolveAccelerationStructure(
                                                       blas, fg::FrameAccessIntent::Write));
                DUCT_TRY_ASSIGN(const auto work,
                                ctx.ResolveBuffer(scratch, fg::FrameAccessIntent::Write));
                return ctx.commandList.BuildAccelerationStructure(
                    {.inputs = {.flags = kAsFlags, .triangles = hardware_->bottoms[i].triangles},
                     .result = result,
                     .scratch = work});
            },
            {.hasSideEffects = true}));
        DUCT_TRY(graph.Read(vb, State::AccelerationStructureBuildInputRead, buildStage, queue));
        DUCT_TRY(graph.Read(ib, State::AccelerationStructureBuildInputRead, buildStage, queue));
        DUCT_TRY(graph.BuildAccelerationStructure(blas, scratch, queue));
    }
    const auto instances =
        graph.ImportBuffer("Ray bake instances", hw.instances,
                           {.sizeBytes = hw.instanceBytes,
                            .usage = kGpuAsInput,
                            .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                            .initialState = State::Common,
                            .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner});
    DUCT_TRY(graph.BeginPass(
        "Ray bake TLAS build", fg::PassType::Compute,
        [this, tlas, scratch, instances](fg::ExecuteContext& ctx) -> Result<void> {
            DUCT_TRY_ASSIGN(const auto result,
                            ctx.ResolveAccelerationStructure(tlas, fg::FrameAccessIntent::Write));
            DUCT_TRY_ASSIGN(const auto work,
                            ctx.ResolveBuffer(scratch, fg::FrameAccessIntent::Write));
            DUCT_TRY_ASSIGN(const auto source,
                            ctx.ResolveBuffer(instances, fg::FrameAccessIntent::Read));
            return ctx.commandList.BuildAccelerationStructure(
                {.inputs = {.kind = rhi::AccelerationStructureKind::TopLevel,
                            .flags = kAsFlags,
                            .instances = {.buffer = source, .count = hardware_->instanceCount}},
                 .result = result,
                 .scratch = work});
        },
        {.hasSideEffects = true}));
    DUCT_TRY(graph.Read(instances, State::AccelerationStructureBuildInputRead, buildStage, queue));
    for (auto blas : blases)
        DUCT_TRY(graph.ReadAccelerationStructure(blas, buildStage, queue));
    DUCT_TRY(graph.BuildAccelerationStructure(tlas, scratch, queue));
    return Result<fg::ResourceHandle>::Ok(tlas);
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
    hw.builtAt.reset();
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
         .initialState = lastUse_ ? rhi::ResourceState::ShaderWrite : rhi::ResourceState::Common,
         .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner});
}

void RayBakeGpuScene::RecordSubmission(rhi::GpuRetirementToken submitted) noexcept {
    if (!lastUse_ || lastUse_->progress < submitted.progress)
        lastUse_ = submitted;
    if (hardware_ && !hardware_->submitted) {
        hardware_->submitted = true;
        hardware_->builtAt = submitted;
    }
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
            device.DestroyAccelerationStructure(hardware_->tlas);
            for (const auto& bottom : hardware_->bottoms)
                device.DestroyAccelerationStructure(bottom.blas);
            hardware_.reset();
        }
        DUCT_TRY(gpu_.RetireBuffer(buffer_, *token));
    }
    buffer_.Reset();
    return Result<void>::Ok();
}

} // namespace duct::render_runtime
