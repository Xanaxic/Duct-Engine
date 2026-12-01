#include "engine/rendering/pipelines/forward/forward_light_clusters.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/math/epsilon.h"
#include "engine/core/math/geometry.h"
#include "engine/core/profiler/profiler.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/shader_system/shader_library.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <string>

namespace duct::render_pipeline_forward {
namespace {

[[nodiscard]] auto InvalidGrid(std::string text) -> Result<LightClusterInput> {
    return Result<LightClusterInput>::Err(ErrorCode::InvalidData, std::move(text),
                                          ErrorSubsystem::Rendering);
}

constexpr auto kTableUsage =
    rhi::BufferUsage::TransferDst | rhi::BufferUsage::TransferSrc | rhi::BufferUsage::Storage;
constexpr std::uint32_t kMaxDispatchAxis = 65535;

} // namespace

auto LightClusterProgram::Route(const rhi::Device& device, const LightClusterInput& input,
                                bool hasIndependentGraphics) -> rhi::GpuQueueClass {
    using enum rhi::GpuQueueClass;
    if (!hasIndependentGraphics || input.prefix.empty() ||
        device.GetQueueTopology().Resolve(Compute) != Compute)
        return Graphics;
    // Explicit evidence-driver override. Default admission stays at Graphics until
    // measured cluster grid/light-count buckets repay the extra queue boundary.
    static const bool calibrating = [] {
        constexpr auto key = "DUCT_CALIBRATE_ASYNC_LIGHT_CLUSTERS";
#if defined(_MSC_VER) && defined(_WIN32)
        char* value = nullptr;
        std::size_t length = 0;
        const bool enabled =
            _dupenv_s(&value, &length, key) == 0 && value && std::string_view(value) == "1";
        std::free(value);
        return enabled;
#else
        const auto* value = std::getenv(key);
        return value && std::string_view(value) == "1";
#endif
    }();
    return calibrating ? Compute : Graphics;
}

auto BuildLightClusterInput(std::span<const scene_renderer::RenderLocalLight> lights,
                            const scene_renderer::RenderViewData& camera, render::Extent2D extent)
    -> Result<LightClusterInput> {
    LightClusterInput result;
    if (!camera.hasActiveCamera || lights.empty())
        return Result<LightClusterInput>::Ok(std::move(result));
    const auto frustum = math::BuildFrustumFromViewProjection(camera.viewProjectionMatrix);
    for (std::size_t sourceIndex = 0; sourceIndex < lights.size(); ++sourceIndex) {
        const auto& light = lights[sourceIndex];
        if (!light.enabled || light.intensity == 0 || light.color == math::float3{})
            continue;
        const auto packed = scene_renderer::PackLocalLight(light, light.position);
        const auto radius = std::bit_cast<float>(packed[3]);
        const auto epsilon =
            10.0F * math::kEpsilon * std::max({1.0F, light.range, math::Length(light.position)});
        if (std::ranges::any_of(frustum.planes, [&](const auto& plane) {
                return SignedDistance(plane, light.position) < -radius - epsilon;
            }))
            continue;
        result.prefix.push_back(packed);
        result.sourceLightIndices.push_back(sourceIndex);
    }
    if (result.prefix.empty())
        return Result<LightClusterInput>::Ok(std::move(result));

    const auto tileCount = [](std::uint32_t pixels) {
        return (std::uint64_t{pixels} + kLightTilePixels - 1) / kLightTilePixels;
    };
    const auto nx = tileCount(extent.width);
    const auto ny = tileCount(extent.height);
    const auto n = result.prefix.size();
    const auto cellCount = nx * ny * kLightDepthSlices;
    constexpr auto maxWords = std::uint64_t{std::numeric_limits<std::uint32_t>::max()};
    const auto wordsPerCell = (n + std::uint64_t{31}) / 32;
    if (n > maxWords / 16 || cellCount == 0 || cellCount > (maxWords - 16 * n) / wordsPerCell) {
        return InvalidGrid(
            "Local light table exceeds the shader address space: " + std::to_string(extent.width) +
            "x" + std::to_string(extent.height) + ", lights=" + std::to_string(n));
    }
    result.byteSize = 4 * (16 * n + cellCount * wordsPerCell);
    DUCT_TRY_ASSIGN(result.uniforms.inverseProjection, camera.projectionMatrix.TryInverse(),
                    "Local light clusters require an invertible view projection");
    const auto& inverse = result.uniforms.inverseProjection;
    const auto nearPoint = inverse * math::float4{0, 0, 0, 1};
    const auto farPoint = inverse * math::float4{0, 0, 1, 1};
    const float nearDepth = -nearPoint.z / nearPoint.w;
    const float farDepth = -farPoint.z / farPoint.w;
    const bool perspective = camera.projectionMatrix.m[2][3] != 0.0F;
    if (!math::IsFinite(nearDepth) || !math::IsFinite(farDepth) || farDepth <= nearDepth ||
        (perspective && nearDepth <= 0.0F))
        return InvalidGrid("Local light clusters require finite ordered view clip planes");
    result.uniforms.view = camera.viewMatrix;
    result.uniforms.grid = {static_cast<std::uint32_t>(nx), static_cast<std::uint32_t>(ny),
                            static_cast<std::uint32_t>(wordsPerCell),
                            static_cast<std::uint32_t>(n)};
    result.uniforms.extent = {extent.width, extent.height, 0, 0};
    result.uniforms.depth = {nearDepth, farDepth, perspective ? 1.0F : 0.0F,
                             perspective ? std::log(farDepth / nearDepth) : 0.0F};
    return Result<LightClusterInput>::Ok(std::move(result));
}

auto LightClusterProgram::Ensure(rhi::Device& device, const shader::Library& shaders)
    -> Result<void> {
    if (pipeline_.IsValid())
        return Result<void>::Ok();
    const auto build = [&]() -> Result<void> {
        DUCT_TRY_ASSIGN(auto package,
                        shaders.FindVariantStage({.shader = {"scene_renderer.light_clusters"},
                                                  .variant = "default",
                                                  .entryPoint = {"main"}},
                                                 shader::Stage::Compute, device.GetBackend()));
        DUCT_TRY_ASSIGN(shader_,
                        device.CreateShaderModule({.format = package.bytecode.format,
                                                   .stage = rhi::ShaderStage::Compute,
                                                   .bytecode = package.bytecode.bytes,
                                                   .entryPoint = "main",
                                                   .debugName = "local_light_cluster_compute"}));
        const auto reflected = shader::BuildPipelineLayoutDescriptor(package.reflection);
        DUCT_TRY_ASSIGN(auto frame, FindLayoutGroup(reflected, "Frame"));
        DUCT_TRY_ASSIGN(groupLayout_,
                        CreateBindGroupLayout(device, *frame, "light_cluster_layout"));
        const rhi::PushConstantRange dispatch{.stages = rhi::ShaderStageMask::Compute, .size = 16};
        DUCT_TRY_ASSIGN(
            layout_, device.CreatePipelineLayout({.bindGroupLayouts = std::span{&groupLayout_, 1},
                                                  .pushConstantRanges = std::span{&dispatch, 1}}));
        DUCT_TRY_ASSIGN(pipeline_, device.CreateComputePipeline(
                                       {.computeShader = shader_, .pipelineLayout = layout_}));
        return Result<void>::Ok();
    };
    auto result = build();
    if (result.IsErr())
        Destroy(device);
    return result;
}

void LightClusterProgram::Destroy(rhi::Device& device) noexcept {
    if (pipeline_.IsValid())
        device.DestroyComputePipeline(pipeline_);
    if (layout_.IsValid())
        device.DestroyPipelineLayout(layout_);
    if (groupLayout_.IsValid())
        device.DestroyBindGroupLayout(groupLayout_);
    if (shader_.IsValid())
        device.DestroyShaderModule(shader_);
    *this = {};
}

auto LightClusterProgram::Retire(gpu_runtime::Runtime& gpu, LightClusterSlot& slot,
                                 rhi::GpuRetirementToken token) -> Result<void> {
    if (slot.computeBindings.IsValid()) {
        DUCT_TRY(gpu.RetireBindGroup(slot.computeBindings, token));
        slot.computeBindings.Reset();
    }
    for (auto* buffer : {&slot.staging, &slot.storage, &slot.uniforms}) {
        if (buffer->IsValid()) {
            DUCT_TRY(gpu.RetireBuffer(*buffer, token));
            buffer->Reset();
        }
    }
    slot = {};
    return Result<void>::Ok();
}

auto LightClusterProgram::Append(frame_graph::Builder& graph, gpu_runtime::Runtime& gpu,
                                 const LightClusterInput& input, rhi::FrameResourceContext frame,
                                 LightClusterSlot& slot, rhi::GpuRetirementToken previousUse,
                                 std::string_view output, rhi::GpuQueueClass queue)
    -> Result<frame_graph::ResourceHandle> {
    namespace fg = frame_graph;
    auto& device = gpu.GetDevice();
    const auto sourceBytes = std::as_bytes(std::span{input.prefix});
    const auto uniformBytes = AlignUniformBindingRange(device, sizeof(LightClusterUniforms));
    const auto intent = queue == rhi::GpuQueueClass::Compute ? fg::FrameQueueIntent::Compute
                                                             : fg::FrameQueueIntent::Graphics;
    const bool exclusiveAsync =
        queue == rhi::GpuQueueClass::Compute && device.GetQueueTopology().exclusiveQueueOwnership;
    const auto details = "view " + std::string(output) + " (" +
                         std::to_string(input.uniforms.extent[0]) + "x" +
                         std::to_string(input.uniforms.extent[1]) +
                         ", lights=" + std::to_string(input.prefix.size()) +
                         ", bytes=" + std::to_string(input.byteSize) + ")";
    if (slot.lastUse.IsValid()) {
        DUCT_ASSERT(device.IsFrontierRetired(slot.lastUse.frontier),
                    "The acquired frame slot must retire all prior local light reads");
        previousUse = slot.lastUse;
    }
    if (!slot.computeBindings.IsValid() || slot.queue != queue ||
        slot.storageBytes < input.byteSize || slot.stagingBytes < sourceBytes.size()) {
        std::uint64_t deviceLocalBudget = 0;
        for (const auto& heap : gpu.CaptureMemoryBudgetSnapshot().heaps) {
            if (heap.budgetSupported && heap.domain == rhi::GpuMemoryDomain::DeviceLocal)
                deviceLocalBudget = std::max(deviceLocalBudget, heap.budgetBytes);
        }
        if (deviceLocalBudget != 0 && input.byteSize > deviceLocalBudget) {
            return Result<fg::ResourceHandle>::Err(
                ErrorCode::OutOfGPUMemory,
                "Local light table exceeds the device-local budget for " + details,
                ErrorSubsystem::Rendering);
        }
        DUCT_TRY(Retire(gpu, slot, previousUse));
        slot.allocatedFrame = frame.frameSerial;
        slot.queue = queue;
        slot.stagingBytes = sourceBytes.size();
        slot.storageBytes = input.byteSize;
        DUCT_TRY_ASSIGN(slot.staging,
                        gpu.CreateBuffer({.size = slot.stagingBytes,
                                          .usage = rhi::BufferUsage::TransferSrc,
                                          .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                                          .debugName = "local_light_staging"}),
                        details);
        DUCT_TRY_ASSIGN(slot.storage,
                        gpu.CreateBuffer({.size = slot.storageBytes,
                                          .usage = kTableUsage,
                                          .debugName = "local_light_table"}),
                        details);
        DUCT_TRY_ASSIGN(slot.uniforms,
                        gpu.CreateBuffer({.size = uniformBytes,
                                          .usage = rhi::BufferUsage::Uniform,
                                          .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                                          .debugName = "local_light_cluster_uniforms"}),
                        details);
        DUCT_TRY_ASSIGN(slot.computeBindings,
                        gpu.AllocateBindGroup({.layout = groupLayout_,
                                               .kind = gpu_runtime::DescriptorKind::StorageBuffer,
                                               .debugName = "local_light_cluster_bindings"}),
                        details);
        const std::array writes{
            rhi::BindGroupWrite{
                .bindGroup = slot.computeBindings,
                .binding = 0,
                .type = rhi::BindingType::StorageBuffer,
                .buffer = {.buffer = slot.storage, .range = slot.storageBytes, .stride = 4}},
            rhi::BindGroupWrite{.bindGroup = slot.computeBindings,
                                .binding = 1,
                                .type = rhi::BindingType::UniformBuffer,
                                .buffer = {.buffer = slot.uniforms, .range = uniformBytes}}};
        DUCT_TRY(gpu.UpdateBindGroup(writes), details);
    }
    {
        DUCT_PROFILE_SCOPE("Write local light staging", profiler::Owner::Scene);
        DUCT_TRY(device.WriteBuffer(slot.staging, 0, sourceBytes), details);
        DUCT_TRY(device.WriteBuffer(slot.uniforms, 0, std::as_bytes(std::span{&input.uniforms, 1})),
                 details);
    }

    const auto staging =
        graph.ImportBuffer(("local_light_staging/" + std::string(output)).c_str(), slot.staging,
                           {.sizeBytes = slot.stagingBytes,
                            .usage = rhi::BufferUsage::TransferSrc,
                            .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                            .initialState = rhi::ResourceState::CopySrc,
                            .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                            .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
    const auto uniforms =
        graph.ImportBuffer("local_light_cluster_uniforms", slot.uniforms,
                           {.sizeBytes = uniformBytes,
                            .usage = rhi::BufferUsage::Uniform,
                            .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                            .initialState = rhi::ResourceState::UniformBuffer,
                            .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                            .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
    const auto table =
        graph.ImportBuffer(("local_light_table/" + std::string(output)).c_str(), slot.storage,
                           {.sizeBytes = slot.storageBytes,
                            .usage = kTableUsage,
                            .initialState = slot.returningToCompute ? slot.returningToCompute->after
                                                                    : rhi::ResourceState::Common,
                            .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                            .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                            .finalState = exclusiveAsync ? rhi::ResourceState::Undefined
                                                         : rhi::ResourceState::Common});
    if (slot.returningToCompute) {
        auto release = *slot.returningToCompute;
        release.resource = table;
        graph.AcquireSubmittedRelease(release);
    }
    DUCT_TRY(graph.BeginPass(
        "local_light_copy/" + std::string(output), fg::PassType::Copy,
        [source = slot.staging, dest = slot.storage, bytes = sourceBytes.size()](auto& context) {
            return context.commandList.CopyBufferRegion(source, 0, dest, 0, bytes);
        },
        {.displayName = "Local light upload", .preferredQueue = queue}));
    DUCT_TRY(
        graph.Read(staging, rhi::ResourceState::CopySrc, fg::FrameAccessStage::Transfer, intent));
    DUCT_TRY(
        graph.Write(table, rhi::ResourceState::CopyDst, fg::FrameAccessStage::Transfer, intent));
    fg::Builder::PassOptions options{.displayName = "Local light clusters",
                                     .preferredQueue = queue};
    if (queue == rhi::GpuQueueClass::Compute) {
        options.onSubmitted = [&slot, frame](rhi::QueuePoint point) -> Result<void> {
            slot.lastUse = {rhi::FrontierAt(point), frame.frameSerial};
            slot.computeSubmitted = true;
            slot.returningToCompute.reset();
            return Result<void>::Ok();
        };
    }
    DUCT_TRY(graph.BeginPass(
        "local_light_clusters/" + std::string(output), fg::PassType::Compute,
        [pipeline = pipeline_, layout = layout_, group = slot.computeBindings,
         grid = input.uniforms.grid](fg::ExecuteContext& context) -> Result<void> {
            auto& commands = context.commandList;
            DUCT_TRY(commands.SetComputePipeline(pipeline));
            DUCT_TRY(commands.SetComputeBindGroup(0, layout, group));
            for (std::uint32_t y = 0; y < grid[1];) {
                const auto ny = std::min(kMaxDispatchAxis, grid[1] - y);
                for (std::uint32_t x = 0; x < grid[0];) {
                    const auto nx = std::min(kMaxDispatchAxis, grid[0] - x);
                    const std::array<std::uint32_t, 4> base{x, y, 0, 0};
                    DUCT_TRY(commands.PushConstants(layout, rhi::ShaderStageMask::Compute, 0,
                                                    std::as_bytes(std::span{base})));
                    DUCT_TRY(commands.Dispatch(nx, ny, kLightDepthSlices));
                    x += nx;
                }
                y += ny;
            }
            return Result<void>::Ok();
        },
        std::move(options)));
    DUCT_TRY(graph.ReadWriteStorage(table));
    DUCT_TRY(graph.Read(uniforms, rhi::ResourceState::UniformBuffer,
                        fg::FrameAccessStage::ComputeShader, intent));
    if (exclusiveAsync) {
        graph.ExportBufferOwnership({
            .resource = table,
            .destination = queue,
            .state = rhi::ResourceState::CopyDst,
            .onSubmitted =
                [&slot](fg::SubmittedQueueRelease release) { slot.returningToCompute = release; },
        });
    }
    return Result<fg::ResourceHandle>::Ok(table);
}

} // namespace duct::render_pipeline_forward
