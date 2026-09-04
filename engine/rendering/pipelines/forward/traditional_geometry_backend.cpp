#include "traditional_geometry_backend.h"

#include "engine/camera/camera_component.h"
#include "engine/camera/camera_system.h"
#include "engine/core/error/assert.h"
#include "engine/core/error/error_code.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/log/log.h"
#include "engine/core/math/constants.h"
#include "engine/core/math/geometry.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/quat.h"
#include "engine/core/math/vec2.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/ecs/scheduler.h"
#include "engine/ecs/world.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/pipelines/forward/forward_frame_target_manager.h"
#include "engine/rendering/render_assets/material/standard_pbr_material.h"
#include "engine/rendering/render_core/render_overlay.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_shader.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/rendering/scene_renderer/culling_system.h"
#include "engine/rendering/scene_renderer/loaded_mesh_resolver.h"
#include "engine/rendering/scene_renderer/loaded_resource_policy.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/render_camera_system.h"
#include "engine/rendering/scene_renderer/render_environment.h"
#include "engine/rendering/scene_renderer/render_environment_system.h"
#include "engine/rendering/scene_renderer/render_lighting.h"
#include "engine/rendering/scene_renderer/render_lighting_system.h"
#include "engine/rendering/scene_renderer/scene_frame_uniforms.h"
#include "engine/rendering/scene_renderer/scene_renderer.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_ref.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/viewport.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numeric>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::render_pipeline_forward {

static constexpr log::Category kLogCategory{"TraditionalGeometryBackend"};

[[nodiscard]] auto ValidateOverlayPhase(render::RenderOverlayPhase phase) noexcept -> bool {
    switch (phase) {
    case render::RenderOverlayPhase::SceneColorBeforeTonemap:
    case render::RenderOverlayPhase::ViewportColorAfterTonemap:
        return true;
    }
    return false;
}

[[nodiscard]] auto ValidateOverlaySet(const render::RenderOverlaySetDesc& overlaySet,
                                      bool preserveSceneDepth) -> Result<void> {
    std::unordered_set<std::string> ids;
    for (std::size_t overlayIndex = 0; overlayIndex < overlaySet.passes.size(); ++overlayIndex) {
        const auto& overlay = overlaySet.passes[overlayIndex];
        if (overlay.id.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ConfigureOverlayPasses overlay pass id must not be empty",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (!ids.insert(overlay.id).second) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ConfigureOverlayPasses duplicate overlay pass id: " +
                                         overlay.id,
                                     duct::ErrorSubsystem::Rendering);
        }
        if (overlay.phases.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ConfigureOverlayPasses overlay pass '" + overlay.id +
                                         "' must declare at least one phase",
                                     duct::ErrorSubsystem::Rendering);
        }
        std::unordered_set<std::uint8_t> phases;
        for (const auto phase : overlay.phases) {
            if (!ValidateOverlayPhase(phase) ||
                !phases.insert(static_cast<std::uint8_t>(phase)).second) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "ConfigureOverlayPasses overlay pass '" + overlay.id +
                                             "' has an unsupported or duplicate phase",
                                         duct::ErrorSubsystem::Rendering);
            }
        }
        const auto hasPhase = [&overlay](render::RenderOverlayPhase phase) {
            return std::find(overlay.phases.begin(), overlay.phases.end(), phase) !=
                   overlay.phases.end();
        };
        if (overlay.writesSceneColor &&
            !hasPhase(render::RenderOverlayPhase::SceneColorBeforeTonemap)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ConfigureOverlayPasses scene-color writes require pre-tonemap participation",
                duct::ErrorSubsystem::Rendering);
        }
        const bool usesViewportColor = overlay.readsViewportColor || overlay.writesViewportColor;
        if (usesViewportColor != hasPhase(render::RenderOverlayPhase::ViewportColorAfterTonemap)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ConfigureOverlayPasses viewport-color access must match post-tonemap "
                "participation",
                duct::ErrorSubsystem::Rendering);
        }
        if (overlay.readsSceneDepth && !preserveSceneDepth) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ConfigureOverlayPasses overlay pass '" + overlay.id +
                    "' requires preserveSceneDepth=true in ForwardPipelineCreateOptions",
                duct::ErrorSubsystem::Rendering);
        }
        if (!overlay.pass) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ConfigureOverlayPasses overlay pass '" + overlay.id +
                                         "' is null",
                                     duct::ErrorSubsystem::Rendering);
        }
    }
    return Result<void>::Ok();
}

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // frame-local draw payload contains aligned math values
#endif

struct ForwardDrawCommand {
    rhi::BufferHandle vertexBuffer{};
    rhi::BufferHandle indexBuffer{};
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0;
    std::int32_t vertexOffset = 0;
    math::float4x4 model = math::float4x4::Identity();
    rhi::BindGroupHandle materialBindGroup{};
};

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

auto MakeForwardDrawQueuePipelineState(scene_renderer::RenderQueue queue, rhi::Format depthFormat)
    -> Result<ForwardDrawQueuePipelineState> {
    ForwardDrawQueuePipelineState state;
    state.depthStencil.depthTestEnable = true;
    state.depthStencil.depthCompareOp = rhi::CompareOp::Less;
    state.depthStencil.depthAttachmentFormat = depthFormat;

    switch (queue) {
    case scene_renderer::RenderQueue::Opaque:
    case scene_renderer::RenderQueue::AlphaTest:
        state.depthStencil.depthWriteEnable = true;
        return Result<ForwardDrawQueuePipelineState>::Ok(state);
    case scene_renderer::RenderQueue::Transparent:
        state.depthStencil.depthWriteEnable = false;
        state.colorBlend = rhi::ColorBlendState::AlphaBlend();
        return Result<ForwardDrawQueuePipelineState>::Ok(state);
    case scene_renderer::RenderQueue::ShadowCaster:
        break;
    }

    return Result<ForwardDrawQueuePipelineState>::Err(
        ErrorCode::InvalidData,
        "Forward traditional geometry backend unsupported render queue for scene color",
        duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] auto ToOverlaySurfaceCoverage(scene_renderer::RenderQueue queue)
    -> Result<render::RenderOverlaySurfaceCoverage> {
    switch (queue) {
    case scene_renderer::RenderQueue::Opaque:
        return Result<render::RenderOverlaySurfaceCoverage>::Ok(
            render::RenderOverlaySurfaceCoverage::Opaque);
    case scene_renderer::RenderQueue::AlphaTest:
        return Result<render::RenderOverlaySurfaceCoverage>::Ok(
            render::RenderOverlaySurfaceCoverage::AlphaTest);
    case scene_renderer::RenderQueue::Transparent:
        return Result<render::RenderOverlaySurfaceCoverage>::Ok(
            render::RenderOverlaySurfaceCoverage::Transparent);
    case scene_renderer::RenderQueue::ShadowCaster:
        break;
    }
    return Result<render::RenderOverlaySurfaceCoverage>::Err(
        ErrorCode::InvalidData, "Forward overlay draw cannot expose the ShadowCaster queue",
        duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] auto ComputeTransparentCameraDepth(const scene_renderer::RenderItem& item,
                                                 const math::float4x4& viewMatrix)
    -> Result<float> {
    const auto worldPosition = item.worldFromLocal.GetTranslation();
    const auto viewPosition =
        viewMatrix * math::float4{worldPosition.x, worldPosition.y, worldPosition.z, 1.0F};
    if (!std::isfinite(viewPosition.z)) {
        return Result<float>::Err(ErrorCode::InvalidData,
                                  "Forward transparent sort requires finite camera-space depth",
                                  duct::ErrorSubsystem::Rendering);
    }
    return Result<float>::Ok(viewPosition.z);
}

[[nodiscard]] auto StableTransparentTieLess(const scene_renderer::RenderItem& a,
                                            const scene_renderer::RenderItem& b) noexcept -> bool {
    if (a.sortKey != b.sortKey)
        return a.sortKey < b.sortKey;
    if (a.sourceSceneEntity.hi != b.sourceSceneEntity.hi)
        return a.sourceSceneEntity.hi < b.sourceSceneEntity.hi;
    if (a.sourceSceneEntity.lo != b.sourceSceneEntity.lo)
        return a.sourceSceneEntity.lo < b.sourceSceneEntity.lo;
    if (a.sourceRuntimeEntity.generation != b.sourceRuntimeEntity.generation)
        return a.sourceRuntimeEntity.generation < b.sourceRuntimeEntity.generation;
    if (a.sourceRuntimeEntity.index != b.sourceRuntimeEntity.index)
        return a.sourceRuntimeEntity.index < b.sourceRuntimeEntity.index;
    if (a.meshAssetId.hi != b.meshAssetId.hi)
        return a.meshAssetId.hi < b.meshAssetId.hi;
    if (a.meshAssetId.lo != b.meshAssetId.lo)
        return a.meshAssetId.lo < b.meshAssetId.lo;
    if (a.materialAssetId.hi != b.materialAssetId.hi)
        return a.materialAssetId.hi < b.materialAssetId.hi;
    if (a.materialAssetId.lo != b.materialAssetId.lo)
        return a.materialAssetId.lo < b.materialAssetId.lo;
    if (a.resolvedMesh.generation != b.resolvedMesh.generation)
        return a.resolvedMesh.generation < b.resolvedMesh.generation;
    if (a.resolvedMesh.index != b.resolvedMesh.index)
        return a.resolvedMesh.index < b.resolvedMesh.index;
    if (a.resolvedMaterial.generation != b.resolvedMaterial.generation)
        return a.resolvedMaterial.generation < b.resolvedMaterial.generation;
    if (a.resolvedMaterial.index != b.resolvedMaterial.index)
        return a.resolvedMaterial.index < b.resolvedMaterial.index;
    if (a.submeshIndex != b.submeshIndex)
        return a.submeshIndex < b.submeshIndex;
    if (a.materialSlot != b.materialSlot)
        return a.materialSlot < b.materialSlot;
    if (a.firstIndex != b.firstIndex)
        return a.firstIndex < b.firstIndex;
    return a.indexCount < b.indexCount;
}

auto SortForwardTransparentRenderItems(std::span<const scene_renderer::RenderItem> items,
                                       const math::float4x4& viewMatrix)
    -> Result<std::vector<std::size_t>> {
    std::vector<float> depths;
    depths.reserve(items.size());
    for (const auto& item : items) {
        if (item.queue != scene_renderer::RenderQueue::Transparent) {
            return Result<std::vector<std::size_t>>::Err(
                ErrorCode::InvalidData,
                "Forward transparent sort received a non-transparent RenderItem",
                duct::ErrorSubsystem::Rendering);
        }
        auto depth = ComputeTransparentCameraDepth(item, viewMatrix);
        if (depth.IsErr()) {
            return Result<std::vector<std::size_t>>::Err(std::move(depth).TakeError());
        }
        depths.push_back(depth.Unwrap());
    }

    std::vector<std::size_t> order(items.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](std::size_t lhs, std::size_t rhs) {
        const float lhsDepth = depths[lhs];
        const float rhsDepth = depths[rhs];
        if (lhsDepth != rhsDepth) {
            // Duct view space looks down -Z; more negative camera-space Z is farther away.
            return lhsDepth < rhsDepth;
        }
        return StableTransparentTieLess(items[lhs], items[rhs]);
    });
    return Result<std::vector<std::size_t>>::Ok(std::move(order));
}

auto DrawForwardCommands(rhi::RHICommandList& commandList, rhi::PipelineHandle pipelineLayout,
                         std::span<const ForwardDrawCommand> draws) -> Result<void> {
    for (const auto& draw : draws) {
        auto vbSet = commandList.SetVertexBuffer(draw.vertexBuffer);
        if (vbSet.IsErr()) {
            return vbSet;
        }

        auto ibSet = commandList.SetIndexBuffer(draw.indexBuffer);
        if (ibSet.IsErr()) {
            return ibSet;
        }

        auto matBind = commandList.SetBindGroup(1, pipelineLayout, draw.materialBindGroup);
        if (matBind.IsErr()) {
            return matBind;
        }

        auto modelSpan = std::as_bytes(std::span{&draw.model, 1});
        auto pcResult =
            commandList.PushConstants(pipelineLayout, rhi::ShaderStageMask::Vertex, 0, modelSpan);
        if (pcResult.IsErr()) {
            return pcResult;
        }

        auto drawResult =
            commandList.DrawIndexed(draw.indexCount, 1, draw.firstIndex, draw.vertexOffset);
        if (drawResult.IsErr()) {
            return drawResult;
        }
    }
    return Result<void>::Ok();
}

static auto LoadShaderModule(rhi::RHIDevice& device, const shader::ShaderPackage& package,
                             const char* debugName) -> Result<rhi::ShaderHandle> {
    auto stage = shader::ToRhiShaderStage(package.stage);
    if (stage.IsErr()) {
        return Result<rhi::ShaderHandle>::Err(std::move(stage).TakeError());
    }
    rhi::ShaderModuleDesc desc;
    desc.format = package.bytecode.format;
    desc.stage = stage.Unwrap();
    desc.bytecode = package.bytecode.bytes;
    desc.entryPoint = package.entryPoint.value.c_str();
    desc.debugName = debugName;
    return device.CreateShaderModule(desc);
}

static void MergeShaderReflection(shader::ShaderReflection& merged,
                                  const shader::ShaderReflection& next) {
    for (const shader::ShaderResourceBinding& resource : next.resources) {
        auto existing = std::find_if(merged.resources.begin(), merged.resources.end(),
                                     [&resource](const shader::ShaderResourceBinding& candidate) {
                                         return candidate.group == resource.group &&
                                                candidate.slot == resource.slot &&
                                                candidate.name == resource.name &&
                                                candidate.type == resource.type &&
                                                candidate.count == resource.count;
                                     });
        if (existing == merged.resources.end()) {
            merged.resources.push_back(resource);
        } else {
            existing->stages = existing->stages | resource.stages;
        }
    }
    for (const shader::ShaderPushConstantRange& range : next.pushConstants) {
        auto existing = std::find_if(merged.pushConstants.begin(), merged.pushConstants.end(),
                                     [&range](const shader::ShaderPushConstantRange& candidate) {
                                         return candidate.name == range.name &&
                                                candidate.offset == range.offset &&
                                                candidate.size == range.size;
                                     });
        if (existing == merged.pushConstants.end()) {
            merged.pushConstants.push_back(range);
        } else {
            existing->stages = existing->stages | range.stages;
        }
    }
    if (!next.vertexInput.attributes.empty()) {
        merged.vertexInput = next.vertexInput;
    }
}

[[nodiscard]] auto AlignUniformBindingRange(rhi::RHIDevice& device, std::uint64_t byteSize) noexcept
    -> std::uint64_t {
    const std::uint64_t alignment =
        device.GetFeatureProfile().limits.dynamicUniformBufferOffsetAlignment;
    if (alignment <= 1 || byteSize == 0) {
        return byteSize;
    }
    const std::uint64_t remainder = byteSize % alignment;
    return remainder == 0 ? byteSize : byteSize + (alignment - remainder);
}

static auto FindLayoutGroup(const shader::PipelineLayoutDescriptor& layout, std::string_view name)
    -> Result<const shader::PipelineLayoutGroup*> {
    auto it = std::find_if(
        layout.groups.begin(), layout.groups.end(),
        [name](const shader::PipelineLayoutGroup& group) { return group.group.value == name; });
    if (it == layout.groups.end()) {
        return Result<const shader::PipelineLayoutGroup*>::Err(
            ErrorCode::InvalidData,
            "shader reflection is missing required pipeline layout group: " + std::string(name),
            duct::ErrorSubsystem::Rendering);
    }
    return Result<const shader::PipelineLayoutGroup*>::Ok(&*it);
}

static auto CreateBindGroupLayoutFromReflection(rhi::RHIDevice& device,
                                                const shader::PipelineLayoutGroup& group,
                                                const char* debugName)
    -> Result<rhi::BindGroupLayoutHandle> {
    std::vector<rhi::BindGroupLayoutEntry> entries;
    entries.reserve(group.resources.size());
    for (const shader::ShaderResourceBinding& resource : group.resources) {
        entries.push_back(rhi::BindGroupLayoutEntry{
            .binding = resource.slot,
            .type = resource.type,
            .stages = resource.stages,
            .count = resource.count,
        });
    }
    rhi::BindGroupLayoutDesc desc;
    desc.bindings = entries;
    desc.debugName = debugName;
    return device.CreateBindGroupLayout(desc);
}

struct TraditionalGeometryBackend::Impl {
    rhi::RHIDevice* device = nullptr;
    gpu_runtime::GpuRuntime* gpuRuntime = nullptr;
    ecs::World* world = nullptr;
    resource::AssetRegistry* assetRegistry = nullptr;
    resource::ResourceRegistry* resourceRegistry = nullptr;
    jobs::JobSystem* jobSystem = nullptr;
    scene::SceneWorld* sceneWorld = nullptr;
    camera::CameraSystem* cameraSystem = nullptr;
    scene::ComputeWorldTransforms* computeWorldTransforms = nullptr;

    // Sequential ECS scheduler that orchestrates the per-frame systems in place
    // of hand-ordered OnUpdate() calls. Built once after all systems exist; run
    // inside Tick() at the point where SceneViewport is set so behavior is
    // frame-identical to the previous direct-call ordering.
    std::unique_ptr<ecs::Scheduler> scheduler;

    rhi::ShaderHandle vertShader;
    rhi::ShaderHandle fragShader;
    rhi::ShaderHandle skyboxVertShader;
    rhi::ShaderHandle skyboxFragShader;
    rhi::BindGroupLayoutHandle frameBindGroupLayout;
    rhi::BindGroupLayoutHandle materialBindGroupLayout;
    rhi::BindGroupLayoutHandle environmentBindGroupLayout;
    rhi::PipelineHandle pipelineLayout;
    rhi::PipelineHandle pipeline;
    rhi::PipelineHandle transparentPipeline;
    rhi::PipelineHandle skyboxPipeline;
    rhi::BufferHandle frameUBO;
    rhi::BindGroupHandle frameBindGroup;
    ForwardFrameTargetManager frameTargets;

    ForwardCameraSource cameraSource = ForwardCameraSource::EcsWorldCamera;
    ForwardEnvironmentPolicy environmentPolicy = ForwardEnvironmentPolicy::RequireActiveEnvironment;
    bool preserveSceneDepth = false;
    std::vector<render::RenderOverlayPassDesc> overlayPasses;
    std::optional<scene::SceneCameraView> pendingExternalCameraView;

    std::unique_ptr<scene_renderer::RenderCameraSystem> renderCameraSystem;
    std::unique_ptr<scene_renderer::CullingSystem> cullingSystem;
    std::unique_ptr<scene_renderer::SceneRenderer> sceneRenderer;
    std::unique_ptr<render_residency::RenderResidencyManager> residency;
    std::unique_ptr<scene_renderer::RenderEnvironmentSystem> renderEnvironmentSystem;
    std::unique_ptr<scene_renderer::RenderLightingSystem> renderLightingSystem;
    std::vector<ForwardDrawCommand> opaqueDrawCommands;
    std::vector<ForwardDrawCommand> alphaTestDrawCommands;
    std::vector<ForwardDrawCommand> transparentDrawCommands;
    std::vector<render::RenderOverlayMeshDraw> overlayMeshDraws;
    bool overlayMeshDrawsPublished = false;
    rhi::BindGroupHandle currentEnvironmentBindGroup;
    rhi::BindGroupHandle environmentBindGroupOverride;
    bool currentFrameHasEnvironmentLighting = false;
    bool currentFrameDrawSkybox = false;
    scene_renderer::RenderViewData currentViewData{};
    std::optional<ForwardEnvironmentOverride> environmentOverride;
    core::AssetId loadedEnvironmentOverrideAssetId{};
    resource::ResourceHandle<resource::EnvironmentResource> environmentOverrideHandle{};
    rhi::ClearColor clearColor{};
    ForwardPipelineFrameDiagnostics frameDiagnostics;

    ecs::EntityHandle previewMeshEntity = ecs::EntityHandle::Null();
    ecs::EntityHandle previewCameraEntity = ecs::EntityHandle::Null();
    ecs::EntityHandle previewLightEntity = ecs::EntityHandle::Null();
    // Optional editor override: when set, the offscreen targets (SceneColor /
    // SceneDepth / ViewportColor) follow this size instead of the swapchain
    // extent. Runtime "scene" mode leaves it unset (behaviour unchanged).
    bool hasRequestedSize = false;
    std::uint32_t requestedWidth = 0;
    std::uint32_t requestedHeight = 0;
    bool previewBootstrapped = false;
    resource::ResourceHandle<resource::MeshResource> sampleMeshHandle;
    resource::ResourceHandle<resource::TextureResource> sampleTextureHandle;
    resource::ResourceHandle<resource::MaterialResource> sampleMaterialHandle;
    resource::ResourceHandle<resource::TextureResource> brdfLutHandle;
};

void RetireBufferOrFatal(auto& impl, rhi::BufferHandle handle, const char* debugName) noexcept {
    if (!handle.IsValid()) {
        return;
    }
    if (impl.gpuRuntime == nullptr) {
        Fatal("TraditionalGeometryBackend",
              "Forward traditional geometry backend: missing GpuRuntime for resource retirement");
    }
    auto retired =
        gpu_runtime::RetireAfterAlreadyCompletedWork(*impl.gpuRuntime, handle, debugName);
    if (retired.IsErr()) {
        Fatal("TraditionalGeometryBackend", retired.GetError().Message());
    }
}

void RetireBindGroupOrFatal(auto& impl, rhi::BindGroupHandle handle,
                            const char* debugName) noexcept {
    if (!handle.IsValid()) {
        return;
    }
    if (impl.gpuRuntime == nullptr) {
        Fatal("TraditionalGeometryBackend",
              "Forward traditional geometry backend: missing GpuRuntime for resource retirement");
    }
    auto retired =
        gpu_runtime::RetireAfterAlreadyCompletedWork(*impl.gpuRuntime, handle, debugName);
    if (retired.IsErr()) {
        Fatal("TraditionalGeometryBackend", retired.GetError().Message());
    }
}

template <typename ResourceT>
auto LoadRegisteredResource(auto& impl, core::AssetId assetId, std::string_view label)
    -> Result<resource::ResourceHandle<ResourceT>> {
    auto typeResult = impl.assetRegistry->GetRegisteredTypeHash(assetId);
    if (typeResult.IsErr()) {
        return duct::PropagateError(std::move(typeResult).TakeError(),
                                    std::string(label) + " asset is not registered");
    }
    if (typeResult.Unwrap() != resource::ResourceTraits<ResourceT>::GetTypeHash()) {
        return Result<resource::ResourceHandle<ResourceT>>::Err(
            ErrorCode::ResourceTypeMismatch,
            std::string(label) + " asset is registered with the wrong type",
            duct::ErrorSubsystem::Rendering);
    }

    auto pathResult = impl.assetRegistry->GetPath(assetId);
    if (pathResult.IsErr()) {
        return duct::PropagateError(std::move(pathResult).TakeError(),
                                    std::string(label) + " asset path lookup failed");
    }

    auto loadResult = impl.resourceRegistry->template Load<ResourceT>(pathResult.Unwrap());
    if (loadResult.IsErr()) {
        return duct::PropagateError(std::move(loadResult).TakeError(),
                                    std::string(label) + " resource load failed");
    }
    return Result<resource::ResourceHandle<ResourceT>>::Ok(loadResult.Unwrap());
}

auto EnsurePreviewSampleResourcesLoaded(auto& impl) -> Result<void> {
    if (impl.sampleMeshHandle.IsNull() ||
        !impl.resourceRegistry->template IsValid<resource::MeshResource>(impl.sampleMeshHandle)) {
        auto loadResult = LoadRegisteredResource<resource::MeshResource>(
            impl, scene_renderer::kPreviewMeshAssetId, "Forward traditional geometry backend mesh");
        if (loadResult.IsErr()) {
            return Result<void>::Err(std::move(loadResult).TakeError());
        }
        impl.sampleMeshHandle = loadResult.Unwrap();
    }

    if (impl.sampleTextureHandle.IsNull() ||
        !impl.resourceRegistry->template IsValid<resource::TextureResource>(
            impl.sampleTextureHandle)) {
        auto loadResult = LoadRegisteredResource<resource::TextureResource>(
            impl, scene_renderer::kPreviewTextureAssetId,
            "Forward traditional geometry backend texture");
        if (loadResult.IsErr()) {
            return Result<void>::Err(std::move(loadResult).TakeError());
        }
        impl.sampleTextureHandle = loadResult.Unwrap();
    }

    if (impl.sampleMaterialHandle.IsNull() ||
        !impl.resourceRegistry->template IsValid<resource::MaterialResource>(
            impl.sampleMaterialHandle)) {
        auto loadResult = LoadRegisteredResource<resource::MaterialResource>(
            impl, scene_renderer::kPreviewMaterialAssetId,
            "Forward traditional geometry backend material");
        if (loadResult.IsErr()) {
            return Result<void>::Err(std::move(loadResult).TakeError());
        }
        impl.sampleMaterialHandle = loadResult.Unwrap();
    }

    return Result<void>::Ok();
}

auto EnsureBrdfLutLoaded(auto& impl)
    -> Result<resource::ResourceHandle<resource::TextureResource>> {
    if (!impl.brdfLutHandle.IsNull() &&
        impl.resourceRegistry->template IsValid<resource::TextureResource>(impl.brdfLutHandle)) {
        return Result<resource::ResourceHandle<resource::TextureResource>>::Ok(impl.brdfLutHandle);
    }

    auto typeResult = impl.assetRegistry->GetRegisteredTypeHash(scene_renderer::kBrdfLutAssetId);
    if (typeResult.IsErr()) {
        return duct::PropagateError(std::move(typeResult).TakeError(),
                                    "BRDF LUT asset is not registered");
    }
    if (typeResult.Unwrap() != resource::ResourceTraits<resource::TextureResource>::GetTypeHash()) {
        return Result<resource::ResourceHandle<resource::TextureResource>>::Err(
            ErrorCode::ResourceTypeMismatch, "BRDF LUT asset is registered with the wrong type",
            duct::ErrorSubsystem::Rendering);
    }

    auto pathResult = impl.assetRegistry->GetPath(scene_renderer::kBrdfLutAssetId);
    if (pathResult.IsErr()) {
        return duct::PropagateError(std::move(pathResult).TakeError(),
                                    "BRDF LUT asset path lookup failed");
    }

    auto loadResult =
        impl.resourceRegistry->template Load<resource::TextureResource>(pathResult.Unwrap());
    if (loadResult.IsErr()) {
        return duct::PropagateError(std::move(loadResult).TakeError(),
                                    "BRDF LUT resource load failed");
    }
    impl.brdfLutHandle = loadResult.Unwrap();
    return Result<resource::ResourceHandle<resource::TextureResource>>::Ok(impl.brdfLutHandle);
}

auto EnsureEnvironmentOverrideLoaded(auto& impl)
    -> Result<resource::ResourceHandle<resource::EnvironmentResource>> {
    if (!impl.environmentOverride.has_value()) {
        return Result<resource::ResourceHandle<resource::EnvironmentResource>>::Err(
            ErrorCode::InvalidData,
            "Forward traditional geometry backend preview environment override is not set",
            duct::ErrorSubsystem::Rendering);
    }

    const auto assetId = impl.environmentOverride->environmentAssetId;
    if (assetId.IsNull()) {
        return Result<resource::ResourceHandle<resource::EnvironmentResource>>::Err(
            ErrorCode::InvalidData,
            "Forward traditional geometry backend preview environment override asset id is null",
            duct::ErrorSubsystem::Rendering);
    }

    if (impl.loadedEnvironmentOverrideAssetId == assetId &&
        !impl.environmentOverrideHandle.IsNull() &&
        impl.resourceRegistry->template IsValid<resource::EnvironmentResource>(
            impl.environmentOverrideHandle)) {
        return Result<resource::ResourceHandle<resource::EnvironmentResource>>::Ok(
            impl.environmentOverrideHandle);
    }

    auto loadResult = LoadRegisteredResource<resource::EnvironmentResource>(
        impl, assetId, "Forward traditional geometry backend preview environment");
    if (loadResult.IsErr()) {
        return Result<resource::ResourceHandle<resource::EnvironmentResource>>::Err(
            std::move(loadResult).TakeError());
    }
    impl.environmentOverrideHandle = loadResult.Unwrap();
    impl.loadedEnvironmentOverrideAssetId = assetId;
    return Result<resource::ResourceHandle<resource::EnvironmentResource>>::Ok(
        impl.environmentOverrideHandle);
}

auto ResolveEnvironmentBindGroupForFrame(
    auto& impl, resource::ResourceHandle<resource::EnvironmentResource> environmentHandle,
    std::string_view label, render_residency::RenderResidencyUploadTransaction* uploadTransaction)
    -> Result<rhi::BindGroupHandle> {
    auto environmentResult = impl.resourceRegistry->Get(environmentHandle);
    if (environmentResult.IsErr()) {
        return duct::PropagateError(std::move(environmentResult).TakeError(),
                                    std::string(label) + " resource lookup failed");
    }

    auto brdfHandleResult = EnsureBrdfLutLoaded(impl);
    if (brdfHandleResult.IsErr()) {
        return Result<rhi::BindGroupHandle>::Err(std::move(brdfHandleResult).TakeError());
    }
    auto brdfResourceResult = impl.resourceRegistry->Get(brdfHandleResult.Unwrap());
    if (brdfResourceResult.IsErr()) {
        return duct::PropagateError(std::move(brdfResourceResult).TakeError(),
                                    std::string(label) + " BRDF LUT lookup failed");
    }

    auto brdfTextureResult = impl.residency->GetOrUploadTexture(
        brdfHandleResult.Unwrap(), brdfResourceResult.Unwrap(),
        render_residency::TextureResidencyPolicy{
            .slot = resource::MaterialTextureSlot::MetallicRoughness,
            .colorSpace = resource::MaterialColorSpace::Linear,
        },
        uploadTransaction);
    if (brdfTextureResult.IsErr()) {
        return duct::PropagateError(std::move(brdfTextureResult).TakeError(),
                                    std::string(label) + " BRDF LUT GPU upload failed");
    }

    auto environmentEntryResult =
        impl.residency->GetOrUploadEnvironment(environmentHandle, environmentResult.Unwrap().get(),
                                               brdfTextureResult.Unwrap().get(), uploadTransaction);
    if (environmentEntryResult.IsErr()) {
        return duct::PropagateError(std::move(environmentEntryResult).TakeError(),
                                    std::string(label) + " GPU upload failed");
    }
    return Result<rhi::BindGroupHandle>::Ok(environmentEntryResult.Unwrap().get().bindGroup);
}

auto ResolveEnvironmentForFrame(
    auto& impl, render_residency::RenderResidencyUploadTransaction* uploadTransaction)
    -> Result<void> {
    auto environmentDataResult =
        impl.world->template GetSingleton<scene_renderer::RenderEnvironmentData>();
    if (environmentDataResult.IsErr()) {
        return Result<void>::Err(
            std::move(environmentDataResult).TakeError().Code(),
            "Forward traditional geometry backend missing RenderEnvironmentData",
            duct::ErrorSubsystem::Rendering);
    }
    const auto& environmentData = environmentDataResult.Unwrap().get();
    impl.currentEnvironmentBindGroup = {};
    impl.environmentBindGroupOverride = {};
    impl.currentFrameHasEnvironmentLighting = false;
    impl.currentFrameDrawSkybox = false;

    if (!environmentData.hasEnvironment) {
        if (environmentData.status ==
            scene_renderer::RenderEnvironmentStatus::MultipleActiveEnvironments) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Forward traditional geometry backend has multiple active "
                                     "EnvironmentComponent instances",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (environmentData.status == scene_renderer::RenderEnvironmentStatus::NullEnvironmentRef) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Forward traditional geometry backend has an active "
                                     "EnvironmentComponent with a null "
                                     "environment reference",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (environmentData.status != scene_renderer::RenderEnvironmentStatus::NoEnvironment) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Forward traditional geometry backend environment state is "
                                     "inconsistent with the environment status",
                                     duct::ErrorSubsystem::Rendering);
        }

        if (impl.environmentOverride.has_value()) {
            auto environmentHandleResult = EnsureEnvironmentOverrideLoaded(impl);
            if (environmentHandleResult.IsErr()) {
                return duct::PropagateError(
                    std::move(environmentHandleResult).TakeError(),
                    "Forward traditional geometry backend preview environment failed");
            }
            auto bindGroupResult = ResolveEnvironmentBindGroupForFrame(
                impl, environmentHandleResult.Unwrap(),
                "Forward traditional geometry backend preview environment", uploadTransaction);
            if (bindGroupResult.IsErr()) {
                return Result<void>::Err(std::move(bindGroupResult).TakeError());
            }
            impl.environmentBindGroupOverride = bindGroupResult.Unwrap();
            impl.currentEnvironmentBindGroup = impl.environmentBindGroupOverride;
            impl.currentFrameHasEnvironmentLighting = true;
            impl.currentFrameDrawSkybox = impl.environmentOverride->drawSkybox;
            return Result<void>::Ok();
        }

        if (impl.environmentPolicy == ForwardEnvironmentPolicy::RequireActiveEnvironment) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Forward traditional geometry backend requires an active EnvironmentComponent",
                duct::ErrorSubsystem::Rendering);
        }

        ++impl.frameDiagnostics.allowedNoEnvironmentUseCount;
        auto inertResult = impl.residency->GetInertEnvironment(
            render_residency::EnvironmentResidencyPolicy::AllowNoEnvironment, uploadTransaction);
        if (inertResult.IsErr()) {
            return duct::PropagateError(
                std::move(inertResult).TakeError(),
                "Forward traditional geometry backend inert environment failed");
        }
        impl.currentEnvironmentBindGroup = inertResult.Unwrap().get().bindGroup;
        return Result<void>::Ok();
    }

    auto environmentHandleResult =
        scene_renderer::FindLoadedResourceRef<resource::EnvironmentResource>(
            environmentData.environment, *impl.assetRegistry, *impl.resourceRegistry);
    if (environmentHandleResult.IsErr()) {
        return duct::PropagateError(
            std::move(environmentHandleResult).TakeError(),
            "Forward traditional geometry backend environment resolve failed");
    }
    auto bindGroupResult = ResolveEnvironmentBindGroupForFrame(
        impl, environmentHandleResult.Unwrap(), "Forward traditional geometry backend environment",
        uploadTransaction);
    if (bindGroupResult.IsErr()) {
        return Result<void>::Err(std::move(bindGroupResult).TakeError());
    }
    impl.currentEnvironmentBindGroup = bindGroupResult.Unwrap();
    impl.currentFrameHasEnvironmentLighting = true;
    impl.currentFrameDrawSkybox = true;
    return Result<void>::Ok();
}

auto ResolveForwardTexture(auto& impl,
                           const resource::ResourceRef<resource::TextureResource>& textureRef,
                           const render_residency::TextureResidencyRecord& fallbackEntry,
                           resource::MaterialTextureSlot slot, const char* role,
                           render_residency::RenderResidencyUploadTransaction* uploadTransaction)
    -> Result<const render_residency::TextureResidencyRecord*> {
    if (textureRef.IsNull()) {
        return Result<const render_residency::TextureResidencyRecord*>::Ok(&fallbackEntry);
    }

    auto textureHandleResult = scene_renderer::FindLoadedResourceRef<resource::TextureResource>(
        textureRef, *impl.assetRegistry, *impl.resourceRegistry);
    if (textureHandleResult.IsErr()) {
        return duct::PropagateError(std::move(textureHandleResult).TakeError(),
                                    "Forward traditional geometry backend " + std::string(role) +
                                        " texture resolve failed");
    }
    auto textureHandle = textureHandleResult.Unwrap();

    auto textureResult =
        impl.resourceRegistry->template Get<resource::TextureResource>(textureHandle);
    if (textureResult.IsErr()) {
        return duct::PropagateError(std::move(textureResult).TakeError(),
                                    "Forward traditional geometry backend " + std::string(role) +
                                        " texture lookup failed");
    }

    auto colorSpaceResult = render_assets::material::ExpectedStandardPBRTextureColorSpace(slot);
    if (colorSpaceResult.IsErr()) {
        return duct::PropagateError(std::move(colorSpaceResult).TakeError(),
                                    "Forward traditional geometry backend " + std::string(role) +
                                        " texture policy failed");
    }

    auto uploadResult =
        impl.residency->GetOrUploadTexture(textureHandle, textureResult.Unwrap().get(),
                                           render_residency::TextureResidencyPolicy{
                                               .slot = slot,
                                               .colorSpace = colorSpaceResult.Unwrap(),
                                           },
                                           uploadTransaction);
    if (uploadResult.IsErr()) {
        return duct::PropagateError(std::move(uploadResult).TakeError(),
                                    "Forward traditional geometry backend " + std::string(role) +
                                        " texture upload failed");
    }
    return Result<const render_residency::TextureResidencyRecord*>::Ok(
        &uploadResult.Unwrap().get());
}

auto ResolveForwardMaterial(
    auto& impl, const scene_renderer::RenderItem& item,
    const render_residency::TextureResidencyRecord& fallbackAlbedo,
    const render_residency::TextureResidencyRecord& fallbackNormal,
    const render_residency::TextureResidencyRecord& fallbackMetallicRoughness,
    const render_residency::TextureResidencyRecord& fallbackEmissive,
    render_residency::RenderResidencyUploadTransaction* uploadTransaction)
    -> Result<const render_residency::MaterialResidencyRecord*> {
    if (item.resolvedMaterial.IsNull()) {
        return Result<const render_residency::MaterialResidencyRecord*>::Err(
            ErrorCode::InvalidData,
            "Forward traditional geometry backend RenderItem is missing resolvedMaterial",
            duct::ErrorSubsystem::Rendering);
    }

    auto materialResult =
        impl.resourceRegistry->template Get<resource::MaterialResource>(item.resolvedMaterial);
    if (materialResult.IsErr()) {
        return duct::PropagateError(
            std::move(materialResult).TakeError(),
            "Forward traditional geometry backend material lookup failed for RenderItem");
    }
    const auto& material = materialResult.Unwrap().get();
    auto materialValidation = render_assets::material::ValidateForwardStandardPBRMaterial(material);
    if (materialValidation.IsErr()) {
        return duct::PropagateError(
            std::move(materialValidation).TakeError(),
            "Forward traditional geometry backend material validation failed");
    }

    auto albedo = ResolveForwardTexture(impl, material.GetAlbedoMap(), fallbackAlbedo,
                                        resource::MaterialTextureSlot::BaseColor, "albedo",
                                        uploadTransaction);
    if (albedo.IsErr()) {
        return Result<const render_residency::MaterialResidencyRecord*>::Err(
            std::move(albedo).TakeError());
    }
    auto normal =
        ResolveForwardTexture(impl, material.GetNormalMap(), fallbackNormal,
                              resource::MaterialTextureSlot::Normal, "normal", uploadTransaction);
    if (normal.IsErr()) {
        return Result<const render_residency::MaterialResidencyRecord*>::Err(
            std::move(normal).TakeError());
    }
    auto metallicRoughness = ResolveForwardTexture(
        impl, material.GetMetallicRoughnessMap(), fallbackMetallicRoughness,
        resource::MaterialTextureSlot::MetallicRoughness, "metallic-roughness", uploadTransaction);
    if (metallicRoughness.IsErr()) {
        return Result<const render_residency::MaterialResidencyRecord*>::Err(
            std::move(metallicRoughness).TakeError());
    }
    auto emissive = ResolveForwardTexture(impl, material.GetEmissiveMap(), fallbackEmissive,
                                          resource::MaterialTextureSlot::Emissive, "emissive",
                                          uploadTransaction);
    if (emissive.IsErr()) {
        return Result<const render_residency::MaterialResidencyRecord*>::Err(
            std::move(emissive).TakeError());
    }

    auto uploadResult = impl.residency->GetOrUploadMaterial(
        item.resolvedMaterial, material, *albedo.Unwrap(), *normal.Unwrap(),
        *metallicRoughness.Unwrap(), *emissive.Unwrap(), uploadTransaction);
    if (uploadResult.IsErr()) {
        return duct::PropagateError(std::move(uploadResult).TakeError(),
                                    "Forward traditional geometry backend material upload failed");
    }
    return Result<const render_residency::MaterialResidencyRecord*>::Ok(
        &uploadResult.Unwrap().get());
}

auto AppendForwardDrawCommand(
    auto& impl, const scene_renderer::RenderItem& item,
    const render_residency::TextureResidencyRecord& fallbackAlbedo,
    const render_residency::TextureResidencyRecord& fallbackNormal,
    const render_residency::TextureResidencyRecord& fallbackMetallicRoughness,
    const render_residency::TextureResidencyRecord& fallbackEmissive,
    std::vector<ForwardDrawCommand>& outCommands,
    render_residency::RenderResidencyUploadTransaction* uploadTransaction) -> Result<void> {
    if (item.kind != scene_renderer::RenderItemKind::StaticMesh) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Forward traditional geometry backend only supports static mesh RenderItems",
            duct::ErrorSubsystem::Rendering);
    }
    if (item.visibility != scene_renderer::VisibilityClassification::Visible) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Forward traditional geometry backend received a non-visible RenderItem",
            duct::ErrorSubsystem::Rendering);
    }
    if (item.resolvedMesh.IsNull()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Forward traditional geometry backend RenderItem is missing resolvedMesh",
            duct::ErrorSubsystem::Rendering);
    }
    if (item.indexCount == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Forward traditional geometry backend RenderItem has zero "
                                 "indexCount",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto meshResult =
        impl.resourceRegistry->template Get<resource::MeshResource>(item.resolvedMesh);
    if (meshResult.IsErr()) {
        return duct::PropagateError(
            std::move(meshResult).TakeError(),
            "Forward traditional geometry backend mesh lookup failed for RenderItem");
    }
    const auto& mesh = meshResult.Unwrap().get();
    auto meshGpuResult =
        impl.residency->GetOrUploadMesh(item.resolvedMesh, mesh, uploadTransaction);
    if (meshGpuResult.IsErr()) {
        return duct::PropagateError(
            std::move(meshGpuResult).TakeError(),
            "Forward traditional geometry backend mesh GPU upload failed for RenderItem");
    }
    const auto& meshGpu = meshGpuResult.Unwrap().get();

    auto materialResult =
        ResolveForwardMaterial(impl, item, fallbackAlbedo, fallbackNormal,
                               fallbackMetallicRoughness, fallbackEmissive, uploadTransaction);
    if (materialResult.IsErr()) {
        return Result<void>::Err(std::move(materialResult).TakeError());
    }
    const auto* material = materialResult.Unwrap();

    outCommands.push_back(ForwardDrawCommand{
        .vertexBuffer = meshGpu.vertexBuffer,
        .indexBuffer = meshGpu.indexBuffer,
        .firstIndex = item.firstIndex,
        .indexCount = item.indexCount,
        .vertexOffset = 0,
        .model = item.worldFromLocal,
        .materialBindGroup = material->bindGroup,
    });
    auto coverage = ToOverlaySurfaceCoverage(item.queue);
    if (coverage.IsErr()) {
        return Result<void>::Err(std::move(coverage).TakeError());
    }
    impl.overlayMeshDraws.push_back(render::RenderOverlayMeshDraw{
        .sourceSceneEntity = item.sourceSceneEntity,
        .kind = render::RenderOverlayMeshKind::StaticMesh,
        .coverage = coverage.Unwrap(),
        .vertexBuffer = meshGpu.vertexBuffer,
        .indexBuffer = meshGpu.indexBuffer,
        .firstIndex = item.firstIndex,
        .indexCount = item.indexCount,
        .vertexOffset = 0,
        .worldFromLocal = item.worldFromLocal,
    });
    return Result<void>::Ok();
}

auto BuildForwardDrawCommandsFromRenderItems(
    auto& impl, const math::float4x4& viewMatrix,
    render_residency::RenderResidencyUploadTransaction* uploadTransaction) -> Result<void> {
    impl.opaqueDrawCommands.clear();
    impl.alphaTestDrawCommands.clear();
    impl.transparentDrawCommands.clear();
    impl.overlayMeshDraws.clear();

    const auto& batch = impl.sceneRenderer->GetRenderItemBatch();
    const auto items = batch.GetItems();
    if (items.empty()) {
        return Result<void>::Ok();
    }

    auto fallbackAlbedoResource = render_assets::material::MakeStandardPBRFallbackTexture(
        resource::MaterialTextureSlot::BaseColor);
    if (fallbackAlbedoResource.IsErr()) {
        return Result<void>::Err(std::move(fallbackAlbedoResource).TakeError());
    }
    auto fallbackNormalResource = render_assets::material::MakeStandardPBRFallbackTexture(
        resource::MaterialTextureSlot::Normal);
    if (fallbackNormalResource.IsErr()) {
        return Result<void>::Err(std::move(fallbackNormalResource).TakeError());
    }
    auto fallbackMrResource = render_assets::material::MakeStandardPBRFallbackTexture(
        resource::MaterialTextureSlot::MetallicRoughness);
    if (fallbackMrResource.IsErr()) {
        return Result<void>::Err(std::move(fallbackMrResource).TakeError());
    }
    auto fallbackEmissiveResource = render_assets::material::MakeStandardPBRFallbackTexture(
        resource::MaterialTextureSlot::Emissive);
    if (fallbackEmissiveResource.IsErr()) {
        return Result<void>::Err(std::move(fallbackEmissiveResource).TakeError());
    }

    auto fallbackAlbedoResult = impl.residency->CreateExplicitTextureEntry(
        fallbackAlbedoResource.Unwrap(), "forward_standard_pbr_fallback_base_color",
        resource::MaterialTextureSlot::BaseColor, uploadTransaction);
    if (fallbackAlbedoResult.IsErr()) {
        return duct::PropagateError(
            std::move(fallbackAlbedoResult).TakeError(),
            "Forward traditional geometry backend albedo fallback texture failed");
    }
    const auto& fallbackAlbedo = fallbackAlbedoResult.Unwrap().get();

    auto fallbackNormalResult = impl.residency->CreateExplicitTextureEntry(
        fallbackNormalResource.Unwrap(), "forward_standard_pbr_fallback_normal",
        resource::MaterialTextureSlot::Normal, uploadTransaction);
    if (fallbackNormalResult.IsErr()) {
        return duct::PropagateError(
            std::move(fallbackNormalResult).TakeError(),
            "Forward traditional geometry backend normal fallback texture failed");
    }
    const auto& fallbackNormal = fallbackNormalResult.Unwrap().get();

    auto fallbackMrResult = impl.residency->CreateExplicitTextureEntry(
        fallbackMrResource.Unwrap(), "forward_standard_pbr_fallback_metallic_roughness",
        resource::MaterialTextureSlot::MetallicRoughness, uploadTransaction);
    if (fallbackMrResult.IsErr()) {
        return duct::PropagateError(
            std::move(fallbackMrResult).TakeError(),
            "Forward traditional geometry backend metallic-roughness fallback texture failed");
    }
    const auto& fallbackMetallicRoughness = fallbackMrResult.Unwrap().get();

    auto fallbackEmissiveResult = impl.residency->CreateExplicitTextureEntry(
        fallbackEmissiveResource.Unwrap(), "forward_standard_pbr_fallback_emissive",
        resource::MaterialTextureSlot::Emissive, uploadTransaction);
    if (fallbackEmissiveResult.IsErr()) {
        return duct::PropagateError(
            std::move(fallbackEmissiveResult).TakeError(),
            "Forward traditional geometry backend emissive fallback texture failed");
    }
    const auto& fallbackEmissive = fallbackEmissiveResult.Unwrap().get();

    impl.opaqueDrawCommands.reserve(items.size());
    impl.alphaTestDrawCommands.reserve(items.size());
    impl.transparentDrawCommands.reserve(items.size());
    impl.overlayMeshDraws.reserve(items.size());
    std::vector<scene_renderer::RenderItem> transparentItems;
    transparentItems.reserve(items.size());

    for (const auto& item : items) {
        switch (item.queue) {
        case scene_renderer::RenderQueue::Opaque: {
            auto appendResult = AppendForwardDrawCommand(
                impl, item, fallbackAlbedo, fallbackNormal, fallbackMetallicRoughness,
                fallbackEmissive, impl.opaqueDrawCommands, uploadTransaction);
            if (appendResult.IsErr()) {
                return appendResult;
            }
            break;
        }
        case scene_renderer::RenderQueue::AlphaTest: {
            auto appendResult = AppendForwardDrawCommand(
                impl, item, fallbackAlbedo, fallbackNormal, fallbackMetallicRoughness,
                fallbackEmissive, impl.alphaTestDrawCommands, uploadTransaction);
            if (appendResult.IsErr()) {
                return appendResult;
            }
            break;
        }
        case scene_renderer::RenderQueue::Transparent:
            transparentItems.push_back(item);
            break;
        case scene_renderer::RenderQueue::ShadowCaster:
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Forward traditional geometry backend received "
                                     "ShadowCaster item in scene color path",
                                     duct::ErrorSubsystem::Rendering);
        }
    }

    if (!transparentItems.empty()) {
        auto sortOrder = SortForwardTransparentRenderItems(transparentItems, viewMatrix);
        if (sortOrder.IsErr()) {
            return Result<void>::Err(std::move(sortOrder).TakeError());
        }
        for (const auto itemIndex : sortOrder.Unwrap()) {
            auto appendResult = AppendForwardDrawCommand(
                impl, transparentItems[itemIndex], fallbackAlbedo, fallbackNormal,
                fallbackMetallicRoughness, fallbackEmissive, impl.transparentDrawCommands,
                uploadTransaction);
            if (appendResult.IsErr()) {
                return appendResult;
            }
        }
    }

    return Result<void>::Ok();
}

void DestroyPreviewEntity(scene::SceneWorld* sceneWorld, ecs::EntityHandle& entity) noexcept {
    if (sceneWorld != nullptr && !entity.IsNull()) {
        (void)sceneWorld->DestroyEntity(entity);
    }
    entity = ecs::EntityHandle::Null();
}

void DestroyPreviewSceneEntities(auto& impl) noexcept {
    DestroyPreviewEntity(impl.sceneWorld, impl.previewLightEntity);
    DestroyPreviewEntity(impl.sceneWorld, impl.previewCameraEntity);
    DestroyPreviewEntity(impl.sceneWorld, impl.previewMeshEntity);
    impl.previewBootstrapped = false;
}

auto RegisterForwardTraditionalGeometryScene(TraditionalGeometryBackend::Impl& impl)
    -> Result<void> {
    if (impl.previewBootstrapped) {
        return Result<void>::Ok();
    }

    auto loadResult = EnsurePreviewSampleResourcesLoaded(impl);
    if (loadResult.IsErr()) {
        return loadResult;
    }

    auto meshEntityResult = impl.sceneWorld->CreateEntity();
    if (meshEntityResult.IsErr()) {
        return duct::PropagateError(
            std::move(meshEntityResult).TakeError(),
            "Forward traditional geometry backend: failed to create mesh entity");
    }
    auto meshEntity = meshEntityResult.Unwrap();
    impl.previewMeshEntity = meshEntity;
    auto transformResult = impl.world->GetComponent<scene::Transform>(meshEntity);
    if (transformResult.IsErr()) {
        return duct::PropagateError(
            std::move(transformResult).TakeError(),
            "Forward traditional geometry backend mesh entity missing Transform");
    }
    transformResult.Unwrap().get().position = duct::math::float3{0.0F, 0.0F, 0.0F};

    auto& meshRenderer = impl.world->AddComponent<scene::MeshRenderer>(meshEntity).Unwrap().get();
    meshRenderer.meshRef.assetId = scene_renderer::kPreviewMeshAssetId;
    meshRenderer.materialRef.assetId = scene_renderer::kPreviewMaterialAssetId;
    meshRenderer.visible = true;

    auto cameraEntityResult = impl.sceneWorld->CreateEntity();
    if (cameraEntityResult.IsErr()) {
        return duct::PropagateError(
            std::move(cameraEntityResult).TakeError(),
            "Forward traditional geometry backend: failed to create camera entity");
    }
    auto cameraEntity = cameraEntityResult.Unwrap();
    impl.previewCameraEntity = cameraEntity;
    auto cameraTransformResult = impl.world->GetComponent<scene::Transform>(cameraEntity);
    if (cameraTransformResult.IsErr()) {
        return duct::PropagateError(
            std::move(cameraTransformResult).TakeError(),
            "Forward traditional geometry backend camera entity missing Transform");
    }
    {
        auto& transform = cameraTransformResult.Unwrap().get();
        transform.position = duct::math::float3{0.0F, 0.0F, 5.0F};
        transform.rotation = duct::math::Quat::Identity();
    }
    auto& camera = impl.world->AddComponent<camera::CameraComponent>(cameraEntity).Unwrap().get();
    camera.projection = camera::ProjectionType::Perspective;
    camera.fovY = duct::math::kPi / 4.0F;
    camera.nearPlane = 0.1F;
    camera.farPlane = 1000.0F;
    camera.priority = 0;
    camera.active = true;

    auto lightEntityResult = impl.sceneWorld->CreateEntity();
    if (lightEntityResult.IsErr()) {
        return duct::PropagateError(
            std::move(lightEntityResult).TakeError(),
            "Forward traditional geometry backend: failed to create light entity");
    }
    auto lightEntity = lightEntityResult.Unwrap();
    impl.previewLightEntity = lightEntity;
    auto& light = impl.world->AddComponent<scene::DirectionalLight>(lightEntity).Unwrap().get();
    light.directionTowardLight = duct::math::float3{-0.35F, -0.8F, 0.45F};
    light.color = duct::math::float3{1.0F, 0.96F, 0.9F};
    light.intensity = 3.0F;
    light.ambientStrength = 0.04F;

    impl.previewBootstrapped = true;
    return Result<void>::Ok();
}

auto ValidateTraditionalGeometryContext(const ForwardSceneRuntimeContext& context,
                                        ForwardCameraSource cameraSource) -> Result<void> {
    if (!context.window) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardSceneRuntimeContext is missing Window",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (context.rhiDevice == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardSceneRuntimeContext is missing RHIDevice",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!context.primaryPresentationTarget.IsValid()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ForwardSceneRuntimeContext is missing the primary presentation target",
            duct::ErrorSubsystem::Rendering);
    }
    if (context.gpuRuntime == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardSceneRuntimeContext is missing GpuRuntime",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!context.vfs || !context.assetRegistry || !context.resourceRegistry) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardSceneRuntimeContext is missing resource services",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!context.world || !context.sceneWorld || !context.computeWorldTransforms) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardSceneRuntimeContext is missing scene services",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (cameraSource == ForwardCameraSource::EcsWorldCamera && !context.cameraSystem) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardSceneRuntimeContext is missing CameraSystem",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!context.jobSystem) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardSceneRuntimeContext is missing JobSystem",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto TraditionalGeometryBackend::Create(ForwardSceneRuntimeContext& context,
                                        const shader::ShaderLibrary& library,
                                        ForwardPipelineCreateOptions options)
    -> Result<std::unique_ptr<TraditionalGeometryBackend>> {
    auto contextResult = ValidateTraditionalGeometryContext(context, options.cameraSource);
    if (contextResult.IsErr()) {
        return Result<std::unique_ptr<TraditionalGeometryBackend>>::Err(
            std::move(contextResult).TakeError());
    }

    auto path = std::make_unique<TraditionalGeometryBackend>();
    auto impl = std::make_unique<Impl>();
    impl->device = context.rhiDevice;
    impl->gpuRuntime = context.gpuRuntime;
    impl->world = context.world;
    impl->assetRegistry = context.assetRegistry;
    impl->resourceRegistry = context.resourceRegistry;
    impl->jobSystem = context.jobSystem;
    impl->sceneWorld = context.sceneWorld;
    impl->cameraSystem = context.cameraSystem;
    impl->computeWorldTransforms = context.computeWorldTransforms;
    impl->cameraSource = options.cameraSource;
    impl->environmentPolicy = options.environmentPolicy;
    impl->preserveSceneDepth = options.preserveSceneDepth;

    auto failError = [&path,
                      &impl](Error error) -> Result<std::unique_ptr<TraditionalGeometryBackend>> {
        path->impl_ = std::move(impl);
        path->DestroyImpl();
        return Result<std::unique_ptr<TraditionalGeometryBackend>>::Err(std::move(error));
    };
    auto fail = [&](ErrorCode code,
                    std::string message) -> Result<std::unique_ptr<TraditionalGeometryBackend>> {
        return failError(Error(code, std::move(message), ErrorSubsystem::Rendering));
    };

    auto& device = *impl->device;

    // Forward traditional geometry backend always renders with depth, so it requires a negotiated
    // format.
    const rhi::Format sceneDepthFormat = device.GetPreferredDepthFormat();
    if (sceneDepthFormat == rhi::Format::Undefined) {
        return fail(ErrorCode::InvalidData,
                    "TraditionalGeometryBackend requires a depth attachment format, but the device "
                    "supports none of the preferred depth formats");
    }

    const rhi::Backend backend = device.GetBackend();

    shader::ShaderVariantKey sceneKey{
        .shader = shader::ShaderId{"scene_renderer.forward"},
        .variant = "standard_pbr",
        .entryPoint = shader::ShaderEntryPointId{"main"},
    };
    shader::ShaderVariantKey skyboxKey{
        .shader = shader::ShaderId{"scene_renderer.skybox"},
        .variant = "default",
        .entryPoint = shader::ShaderEntryPointId{"main"},
    };
    shader::ShaderVariantKey tonemapKey{
        .shader = shader::ShaderId{"postprocess.tonemap"},
        .variant = "default",
        .entryPoint = shader::ShaderEntryPointId{"main"},
    };

    auto sceneVertPackage =
        library.FindVariantStage(sceneKey, shader::ShaderStage::Vertex, backend);
    if (sceneVertPackage.IsErr()) {
        return failError(std::move(sceneVertPackage).TakeError());
    }
    auto sceneFragPackage =
        library.FindVariantStage(sceneKey, shader::ShaderStage::Fragment, backend);
    if (sceneFragPackage.IsErr()) {
        return failError(std::move(sceneFragPackage).TakeError());
    }
    auto skyboxVertPackage =
        library.FindVariantStage(skyboxKey, shader::ShaderStage::Vertex, backend);
    if (skyboxVertPackage.IsErr()) {
        return failError(std::move(skyboxVertPackage).TakeError());
    }
    auto skyboxFragPackage =
        library.FindVariantStage(skyboxKey, shader::ShaderStage::Fragment, backend);
    if (skyboxFragPackage.IsErr()) {
        return failError(std::move(skyboxFragPackage).TakeError());
    }
    auto tonemapVertPackage =
        library.FindVariantStage(tonemapKey, shader::ShaderStage::Vertex, backend);
    if (tonemapVertPackage.IsErr()) {
        return failError(std::move(tonemapVertPackage).TakeError());
    }
    auto tonemapFragPackage =
        library.FindVariantStage(tonemapKey, shader::ShaderStage::Fragment, backend);
    if (tonemapFragPackage.IsErr()) {
        return failError(std::move(tonemapFragPackage).TakeError());
    }

    shader::ShaderReflection sceneReflection;
    MergeShaderReflection(sceneReflection, sceneVertPackage.Unwrap().reflection);
    MergeShaderReflection(sceneReflection, sceneFragPackage.Unwrap().reflection);
    const shader::PipelineLayoutDescriptor sceneLayout =
        shader::BuildPipelineLayoutDescriptor(sceneReflection);
    const shader::PipelineCacheCompatibilityReport sceneLayoutReport =
        shader::ValidatePipelineLayoutCompatibility(sceneReflection, sceneLayout);
    if (!sceneLayoutReport.compatible) {
        return fail(ErrorCode::InvalidData, "Forward shader reflection/layout mismatch: " +
                                                sceneLayoutReport.diagnostics.front());
    }

    auto vertResult = LoadShaderModule(device, sceneVertPackage.Unwrap(), "scene_vert");
    if (vertResult.IsErr()) {
        return failError(std::move(vertResult).TakeError());
    }
    impl->vertShader = vertResult.Unwrap();

    auto fragResult = LoadShaderModule(device, sceneFragPackage.Unwrap(), "scene_frag");
    if (fragResult.IsErr()) {
        return failError(std::move(fragResult).TakeError());
    }
    impl->fragShader = fragResult.Unwrap();

    auto skyboxVertResult = LoadShaderModule(device, skyboxVertPackage.Unwrap(), "skybox_vert");
    if (skyboxVertResult.IsErr()) {
        return failError(std::move(skyboxVertResult).TakeError());
    }
    impl->skyboxVertShader = skyboxVertResult.Unwrap();

    auto skyboxFragResult = LoadShaderModule(device, skyboxFragPackage.Unwrap(), "skybox_frag");
    if (skyboxFragResult.IsErr()) {
        return failError(std::move(skyboxFragResult).TakeError());
    }
    impl->skyboxFragShader = skyboxFragResult.Unwrap();

    auto frameTargetConfig = impl->frameTargets.Configure(ForwardFrameTargetManagerConfig{
        .device = impl->device,
        .gpuRuntime = impl->gpuRuntime,
        .output = options.output,
        .sceneColorFormat = kForwardSceneColorFormat,
        .sceneDepthFormat = sceneDepthFormat,
        .viewportColorFormat = kForwardViewportColorFormat,
        .sceneColorClearValue = impl->clearColor,
        .tonemapVertexShaderFormat = tonemapVertPackage.Unwrap().bytecode.format,
        .tonemapFragmentShaderFormat = tonemapFragPackage.Unwrap().bytecode.format,
        .tonemapVertexShaderBytecode =
            std::span<const std::byte>{tonemapVertPackage.Unwrap().bytecode.bytes},
        .tonemapFragmentShaderBytecode =
            std::span<const std::byte>{tonemapFragPackage.Unwrap().bytecode.bytes},
        .tonemapVertexEntryPoint = tonemapVertPackage.Unwrap().entryPoint.value,
        .tonemapFragmentEntryPoint = tonemapFragPackage.Unwrap().entryPoint.value,
    });
    if (frameTargetConfig.IsErr()) {
        return failError(std::move(frameTargetConfig).TakeError());
    }

    {
        auto groupResult = FindLayoutGroup(sceneLayout, "Frame");
        if (groupResult.IsErr()) {
            return failError(std::move(groupResult).TakeError());
        }
        auto layoutResult = CreateBindGroupLayoutFromReflection(device, *groupResult.Unwrap(),
                                                                "scene_frame_layout");
        if (layoutResult.IsErr()) {
            return failError(std::move(layoutResult).TakeError());
        }
        impl->frameBindGroupLayout = layoutResult.Unwrap();
    }

    {
        auto groupResult = FindLayoutGroup(sceneLayout, "Material");
        if (groupResult.IsErr()) {
            return failError(std::move(groupResult).TakeError());
        }
        auto layoutResult = CreateBindGroupLayoutFromReflection(device, *groupResult.Unwrap(),
                                                                "scene_material_layout");
        if (layoutResult.IsErr()) {
            return failError(std::move(layoutResult).TakeError());
        }
        impl->materialBindGroupLayout = layoutResult.Unwrap();
    }

    {
        auto groupResult = FindLayoutGroup(sceneLayout, "Environment");
        if (groupResult.IsErr()) {
            return failError(std::move(groupResult).TakeError());
        }
        auto layoutResult = CreateBindGroupLayoutFromReflection(device, *groupResult.Unwrap(),
                                                                "scene_environment_layout");
        if (layoutResult.IsErr()) {
            return failError(std::move(layoutResult).TakeError());
        }
        impl->environmentBindGroupLayout = layoutResult.Unwrap();
    }

    const std::uint64_t frameUniformRange =
        AlignUniformBindingRange(device, sizeof(scene_renderer::SceneFrameUniforms));

    rhi::BufferDesc uboDesc;
    uboDesc.size = frameUniformRange;
    uboDesc.usage = rhi::BufferUsage::Uniform;
    uboDesc.memoryUsage = rhi::MemoryUsage::CpuToGpu;
    uboDesc.debugName = "scene_renderer_frame_ubo";
    auto uboResult = impl->gpuRuntime->CreateBuffer(uboDesc);
    if (uboResult.IsErr()) {
        return failError(std::move(uboResult).TakeError());
    }
    impl->frameUBO = uboResult.Unwrap();

    auto bindGroupResult = impl->gpuRuntime->AllocateBindGroup(gpu_runtime::RuntimeBindGroupDesc{
        .layout = impl->frameBindGroupLayout,
        .scope = gpu_runtime::DescriptorScope::Global,
        .kind = gpu_runtime::DescriptorKind::UniformBuffer,
        .debugName = "scene_renderer_frame_bind_group",
    });
    if (bindGroupResult.IsErr()) {
        return failError(std::move(bindGroupResult).TakeError());
    }
    impl->frameBindGroup = bindGroupResult.Unwrap();

    std::array<rhi::BindGroupWrite, 1> writes{{
        rhi::BindGroupWrite{
            .bindGroup = impl->frameBindGroup,
            .binding = 0,
            .type = rhi::BindingType::UniformBuffer,
            .buffer =
                rhi::BufferBinding{
                    .buffer = impl->frameUBO,
                    .offset = 0,
                    .range = frameUniformRange,
                },
        },
    }};
    auto updateResult = impl->gpuRuntime->UpdateBindGroup(writes);
    if (updateResult.IsErr()) {
        return failError(std::move(updateResult).TakeError());
    }

    std::array<rhi::BindGroupLayoutHandle, 3> bindGroupLayouts{impl->frameBindGroupLayout,
                                                               impl->materialBindGroupLayout,
                                                               impl->environmentBindGroupLayout};
    std::vector<rhi::PushConstantRange> pushConstantRanges;
    pushConstantRanges.reserve(sceneLayout.pushConstants.size());
    for (const shader::ShaderPushConstantRange& range : sceneLayout.pushConstants) {
        pushConstantRanges.push_back(rhi::PushConstantRange{
            .stages = range.stages,
            .offset = range.offset,
            .size = range.size,
        });
    }

    rhi::PipelineLayoutDesc layoutDesc;
    layoutDesc.bindGroupLayouts = bindGroupLayouts;
    layoutDesc.pushConstantRanges = pushConstantRanges;
    layoutDesc.debugName = "scene_renderer_layout";
    auto layoutResult = device.CreatePipelineLayout(layoutDesc);
    if (layoutResult.IsErr()) {
        return failError(std::move(layoutResult).TakeError());
    }
    impl->pipelineLayout = layoutResult.Unwrap();

    auto targetInfoResult = device.GetPresentationTargetInfo(context.primaryPresentationTarget);
    if (targetInfoResult.IsErr()) {
        return failError(std::move(targetInfoResult).TakeError());
    }
    const auto targetInfo = targetInfoResult.Unwrap();
    auto targetDesc = impl->frameTargets.UpdateRenderTargets(targetInfo.width, targetInfo.height,
                                                             targetInfo.width, targetInfo.height,
                                                             targetInfo.colorFormat);
    if (targetDesc.IsErr()) {
        return failError(std::move(targetDesc).TakeError());
    }
    auto targetResult = impl->frameTargets.EnsurePersistentTargetsAndTonemap();
    if (targetResult.IsErr()) {
        return failError(std::move(targetResult).TakeError());
    }

    std::array<rhi::VertexAttributeDesc, 4> attrs{{
        {.location = 0, .format = rhi::VertexFormat::Float32x3, .offset = 0},
        {.location = 1, .format = rhi::VertexFormat::Float32x3, .offset = 12},
        {.location = 2, .format = rhi::VertexFormat::Float32x2, .offset = 24},
        {.location = 3, .format = rhi::VertexFormat::Float32x4, .offset = 32},
    }};
    rhi::VertexBufferLayoutDesc vbLayout{
        .binding = 0,
        .stride = static_cast<std::uint32_t>(sizeof(resource::StaticMeshVertex)),
        .attributes = std::span<const rhi::VertexAttributeDesc>(attrs),
    };
    rhi::GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = impl->vertShader;
    pipelineDesc.fragmentShader = impl->fragShader;
    pipelineDesc.pipelineLayout = impl->pipelineLayout;
    pipelineDesc.colorAttachmentFormat = impl->frameTargets.SceneColorFormat();
    pipelineDesc.topology = rhi::PrimitiveTopology::TriangleList;
    pipelineDesc.vertexBuffers = std::span<const rhi::VertexBufferLayoutDesc>(&vbLayout, 1);
    auto opaquePipelineState = MakeForwardDrawQueuePipelineState(
        scene_renderer::RenderQueue::Opaque, impl->frameTargets.SceneDepthFormat());
    if (opaquePipelineState.IsErr()) {
        return failError(std::move(opaquePipelineState).TakeError());
    }
    pipelineDesc.depthStencil = opaquePipelineState.Unwrap().depthStencil;
    pipelineDesc.colorBlend = opaquePipelineState.Unwrap().colorBlend;
    pipelineDesc.debugName = "scene_renderer_pipeline";

    auto pipelineResult = device.CreateGraphicsPipeline(pipelineDesc);
    if (pipelineResult.IsErr()) {
        return failError(std::move(pipelineResult).TakeError());
    }
    impl->pipeline = pipelineResult.Unwrap();

    rhi::GraphicsPipelineDesc transparentPipelineDesc = pipelineDesc;
    auto transparentPipelineState = MakeForwardDrawQueuePipelineState(
        scene_renderer::RenderQueue::Transparent, impl->frameTargets.SceneDepthFormat());
    if (transparentPipelineState.IsErr()) {
        return failError(std::move(transparentPipelineState).TakeError());
    }
    transparentPipelineDesc.depthStencil = transparentPipelineState.Unwrap().depthStencil;
    transparentPipelineDesc.colorBlend = transparentPipelineState.Unwrap().colorBlend;
    transparentPipelineDesc.debugName = "scene_renderer_transparent_pipeline";

    auto transparentPipelineResult = device.CreateGraphicsPipeline(transparentPipelineDesc);
    if (transparentPipelineResult.IsErr()) {
        return failError(std::move(transparentPipelineResult).TakeError());
    }
    impl->transparentPipeline = transparentPipelineResult.Unwrap();

    rhi::GraphicsPipelineDesc skyboxDesc;
    skyboxDesc.vertexShader = impl->skyboxVertShader;
    skyboxDesc.fragmentShader = impl->skyboxFragShader;
    skyboxDesc.pipelineLayout = impl->pipelineLayout;
    skyboxDesc.colorAttachmentFormat = impl->frameTargets.SceneColorFormat();
    skyboxDesc.topology = rhi::PrimitiveTopology::TriangleList;
    skyboxDesc.depthStencil.depthAttachmentFormat = impl->frameTargets.SceneDepthFormat();
    skyboxDesc.debugName = "scene_skybox_pipeline";

    auto skyboxPipelineResult = device.CreateGraphicsPipeline(skyboxDesc);
    if (skyboxPipelineResult.IsErr()) {
        return failError(std::move(skyboxPipelineResult).TakeError());
    }
    impl->skyboxPipeline = skyboxPipelineResult.Unwrap();

    impl->residency = std::make_unique<render_residency::RenderResidencyManager>(
        device, *impl->gpuRuntime, impl->materialBindGroupLayout, impl->environmentBindGroupLayout);
    impl->renderCameraSystem = std::make_unique<scene_renderer::RenderCameraSystem>(*impl->world);
    impl->renderLightingSystem =
        std::make_unique<scene_renderer::RenderLightingSystem>(*impl->world);
    impl->renderEnvironmentSystem =
        std::make_unique<scene_renderer::RenderEnvironmentSystem>(*impl->world);
    impl->sceneRenderer = std::make_unique<scene_renderer::SceneRenderer>(
        *impl->world, *impl->resourceRegistry, *impl->assetRegistry, *impl->residency);
    impl->cullingSystem = std::make_unique<scene_renderer::CullingSystem>(
        *impl->world, *impl->assetRegistry, *impl->resourceRegistry, *impl->jobSystem);

    // Build the sequential scheduler now that every system exists. External
    // editor cameras intentionally bypass CameraSystem: the editor owns camera
    // state and submits SceneCameraView each frame instead of creating a scene
    // CameraComponent entity that serializer would need to special-case.
    if (impl->computeWorldTransforms == nullptr) {
        return fail(
            ErrorCode::InvalidData,
            "Forward traditional geometry backend requires computeWorldTransforms in context");
    }
    impl->scheduler = std::make_unique<ecs::Scheduler>(*impl->world);
    impl->scheduler->RegisterSystem(ecs::Stage::PostUpdate, *impl->computeWorldTransforms);
    std::optional<ecs::SystemId> cameraId;
    if (impl->cameraSource == ForwardCameraSource::EcsWorldCamera) {
        if (impl->cameraSystem == nullptr) {
            return fail(ErrorCode::InvalidData, "Forward traditional geometry backend requires "
                                                "cameraSystem in EcsWorldCamera mode");
        }
        cameraId = impl->scheduler->RegisterSystem(ecs::Stage::PreRender, *impl->cameraSystem);
    }
    const auto renderCameraId =
        impl->scheduler->RegisterSystem(ecs::Stage::PreRender, *impl->renderCameraSystem);
    const auto renderLightingId =
        impl->scheduler->RegisterSystem(ecs::Stage::PreRender, *impl->renderLightingSystem);
    const auto renderEnvironmentId =
        impl->scheduler->RegisterSystem(ecs::Stage::PreRender, *impl->renderEnvironmentSystem);
    if (cameraId.has_value()) {
        if (auto depResult = impl->scheduler->AddDependency(*cameraId, renderCameraId);
            depResult.IsErr()) {
            return failError(std::move(depResult).TakeError().WithContext(
                "Forward traditional geometry backend scheduler dependency failed"));
        }
    }
    if (auto depResult = impl->scheduler->AddDependency(renderCameraId, renderLightingId);
        depResult.IsErr()) {
        return failError(std::move(depResult).TakeError().WithContext(
            "Forward traditional geometry backend scheduler dependency failed"));
    }
    if (auto depResult = impl->scheduler->AddDependency(renderCameraId, renderEnvironmentId);
        depResult.IsErr()) {
        return failError(std::move(depResult).TakeError().WithContext(
            "Forward traditional geometry backend scheduler dependency failed"));
    }
    if (auto buildResult = impl->scheduler->Build(); buildResult.IsErr()) {
        return failError(
            std::move(buildResult)
                .TakeError()
                .WithContext("Forward traditional geometry backend scheduler build failed"));
    }

    if (options.bootstrapSampleScene) {
        auto bootstrapResult = RegisterForwardTraditionalGeometryScene(*impl);
        if (bootstrapResult.IsErr()) {
            return failError(std::move(bootstrapResult).TakeError());
        }
    }

    log::Write(log::Level::Info, kLogCategory,
               "Forward traditional geometry backend render path created (%ux%u)",
               impl->frameTargets.OffscreenWidth(), impl->frameTargets.OffscreenHeight());

    path->impl_ = std::move(impl);
    return Result<std::unique_ptr<TraditionalGeometryBackend>>::Ok(std::move(path));
}

TraditionalGeometryBackend::TraditionalGeometryBackend() noexcept = default;

TraditionalGeometryBackend::~TraditionalGeometryBackend() {
    DestroyImpl();
}

void TraditionalGeometryBackend::DestroyImpl() noexcept {
    if (!impl_ || !impl_->device) {
        return;
    }

    auto* device = impl_->device;
    device->WaitIdle();
    impl_->sceneRenderer.reset();
    impl_->cullingSystem.reset();
    impl_->renderLightingSystem.reset();
    impl_->renderEnvironmentSystem.reset();
    impl_->renderCameraSystem.reset();
    impl_->residency.reset();
    DestroyPreviewSceneEntities(*impl_);

    if (impl_->resourceRegistry) {
        if (!impl_->brdfLutHandle.IsNull()) {
            (void)impl_->resourceRegistry->Unload<resource::TextureResource>(impl_->brdfLutHandle);
            impl_->brdfLutHandle = {};
        }
        if (!impl_->sampleMaterialHandle.IsNull()) {
            (void)impl_->resourceRegistry->Unload<resource::MaterialResource>(
                impl_->sampleMaterialHandle);
            impl_->sampleMaterialHandle = {};
        }
        if (!impl_->sampleTextureHandle.IsNull()) {
            (void)impl_->resourceRegistry->Unload<resource::TextureResource>(
                impl_->sampleTextureHandle);
            impl_->sampleTextureHandle = {};
        }
        if (!impl_->sampleMeshHandle.IsNull()) {
            (void)impl_->resourceRegistry->Unload<resource::MeshResource>(impl_->sampleMeshHandle);
            impl_->sampleMeshHandle = {};
        }
    }

    if (impl_->frameBindGroup.IsValid()) {
        RetireBindGroupOrFatal(*impl_, impl_->frameBindGroup,
                               "scene_renderer_frame_bind_group_destroy");
        impl_->frameBindGroup.Reset();
    }
    if (impl_->frameUBO.IsValid()) {
        RetireBufferOrFatal(*impl_, impl_->frameUBO, "scene_renderer_frame_ubo_destroy");
        impl_->frameUBO.Reset();
    }

    impl_->frameTargets.DestroyResourcesOrFatal();

    device->DestroyGraphicsPipeline(impl_->skyboxPipeline);
    impl_->skyboxPipeline.Reset();
    device->DestroyGraphicsPipeline(impl_->transparentPipeline);
    impl_->transparentPipeline.Reset();
    device->DestroyGraphicsPipeline(impl_->pipeline);
    impl_->pipeline.Reset();
    device->DestroyPipelineLayout(impl_->pipelineLayout);
    impl_->pipelineLayout.Reset();

    if (impl_->frameBindGroupLayout.IsValid()) {
        device->DestroyBindGroupLayout(impl_->frameBindGroupLayout);
    }
    if (impl_->materialBindGroupLayout.IsValid()) {
        device->DestroyBindGroupLayout(impl_->materialBindGroupLayout);
    }
    if (impl_->environmentBindGroupLayout.IsValid()) {
        device->DestroyBindGroupLayout(impl_->environmentBindGroupLayout);
    }

    device->DestroyShaderModule(impl_->fragShader);
    impl_->fragShader.Reset();
    device->DestroyShaderModule(impl_->vertShader);
    impl_->vertShader.Reset();
    device->DestroyShaderModule(impl_->skyboxFragShader);
    impl_->skyboxFragShader.Reset();
    device->DestroyShaderModule(impl_->skyboxVertShader);
    impl_->skyboxVertShader.Reset();

    impl_->device = nullptr;
    log::Write(log::Level::Info, kLogCategory,
               "Forward traditional geometry backend render path destroyed");
}

auto TraditionalGeometryBackend::Name() const noexcept -> std::string_view {
    return "scene";
}

auto TraditionalGeometryBackend::Tick(ForwardSceneRuntimeContext& engine) -> Result<void> {
    impl_->frameDiagnostics = {};
    impl_->overlayMeshDrawsPublished = false;

    auto contextResult = ValidateTraditionalGeometryContext(engine, impl_->cameraSource);
    if (contextResult.IsErr()) {
        return contextResult;
    }

    auto targetInfoResult =
        engine.rhiDevice->GetPresentationTargetInfo(engine.primaryPresentationTarget);
    if (targetInfoResult.IsOk()) {
        const auto targetInfo = targetInfoResult.Unwrap();
        const std::uint32_t swapchainWidth = targetInfo.width;
        const std::uint32_t swapchainHeight = targetInfo.height;
        const rhi::Format swapchainFormat = targetInfo.colorFormat;
        std::uint32_t targetWidth = swapchainWidth;
        std::uint32_t targetHeight = swapchainHeight;
        if (impl_->hasRequestedSize) {
            targetWidth = impl_->requestedWidth;
            targetHeight = impl_->requestedHeight;
        }
        auto targetDesc = impl_->frameTargets.UpdateRenderTargets(
            targetWidth, targetHeight, swapchainWidth, swapchainHeight, swapchainFormat);
        if (targetDesc.IsErr()) {
            return targetDesc;
        }
    } else {
        return duct::PropagateError(
            std::move(targetInfoResult).TakeError(),
            "Forward traditional geometry backend presentation target query failed");
    }

    auto targetResult = impl_->frameTargets.EnsurePersistentTargetsAndTonemap();
    if (targetResult.IsErr()) {
        return targetResult;
    }

    float aspectRatio = 0.0F;
    if (impl_->cameraSource == ForwardCameraSource::EcsWorldCamera) {
        aspectRatio = 16.0F / 9.0F;
    }
    if (impl_->frameTargets.OffscreenWidth() > 0 && impl_->frameTargets.OffscreenHeight() > 0) {
        aspectRatio = static_cast<float>(impl_->frameTargets.OffscreenWidth()) /
                      static_cast<float>(impl_->frameTargets.OffscreenHeight());
    }
    impl_->world->SetSingleton<scene::SceneViewport>(scene::SceneViewport{aspectRatio});

    if (impl_->cameraSource == ForwardCameraSource::ExternalSceneCameraView) {
        if (impl_->pendingExternalCameraView.has_value()) {
            impl_->world->SetSingleton<scene::SceneCameraView>(*impl_->pendingExternalCameraView);
            impl_->pendingExternalCameraView.reset();
        } else {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ExternalSceneCameraView mode requires SetExternalCameraView before Extract",
                duct::ErrorSubsystem::Rendering);
        }
    }

    // Run the sequential scheduler now that SceneViewport is set. It flushes world
    // transforms (PostUpdate) and runs the render-side extraction systems
    // in a deterministic order. In external camera mode, RenderCameraSystem reads
    // the SceneCameraView written above rather than a CameraSystem output.
    // cullingSystem and sceneRenderer follow as direct render-internal calls.
    if (auto execResult = impl_->scheduler->Execute(); execResult.IsErr()) {
        return duct::PropagateError(
            std::move(execResult).TakeError(),
            "Forward traditional geometry backend scheduler execute failed");
    }

    auto cullResult = impl_->cullingSystem->Run();
    if (cullResult.IsErr()) {
        return Result<void>::Err(std::move(cullResult).TakeError());
    }

    auto uploadTransactionResult = impl_->residency->BeginUploadTransaction();
    if (uploadTransactionResult.IsErr()) {
        return duct::PropagateError(std::move(uploadTransactionResult).TakeError(),
                                    "Forward upload transaction begin failed");
    }
    auto uploadTransaction = std::move(uploadTransactionResult).Unwrap();

    auto renderResult = impl_->sceneRenderer->OnUpdate(&uploadTransaction);
    if (renderResult.IsErr()) {
        return Result<void>::Err(std::move(renderResult).TakeError());
    }
    auto viewDataResult = impl_->world->GetSingleton<scene_renderer::RenderViewData>();
    if (viewDataResult.IsErr()) {
        return Result<void>::Err(std::move(viewDataResult).TakeError().Code(),
                                 "Forward traditional geometry backend missing RenderViewData",
                                 duct::ErrorSubsystem::Rendering);
    }
    impl_->currentViewData = viewDataResult.Unwrap().get();

    auto drawCommandResult = BuildForwardDrawCommandsFromRenderItems(
        *impl_, impl_->currentViewData.viewMatrix, &uploadTransaction);
    if (drawCommandResult.IsErr()) {
        return duct::PropagateError(
            std::move(drawCommandResult).TakeError(),
            "Forward traditional geometry backend RenderItem draw build failed");
    }

    auto environmentResult = ResolveEnvironmentForFrame(*impl_, &uploadTransaction);
    if (environmentResult.IsErr()) {
        return environmentResult;
    }
    auto uploadSubmitResult = impl_->residency->SubmitUploadTransaction(uploadTransaction);
    if (uploadSubmitResult.IsErr()) {
        return duct::PropagateError(std::move(uploadSubmitResult).TakeError(),
                                    "Forward upload transaction submit failed");
    }

    auto lightingDataResult = impl_->world->GetSingleton<scene_renderer::RenderLightingData>();
    if (lightingDataResult.IsErr()) {
        return Result<void>::Err(std::move(lightingDataResult).TakeError().Code(),
                                 "Forward traditional geometry backend missing RenderLightingData",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto frameUniformsResult = scene_renderer::BuildSceneFrameUniforms(
        impl_->currentViewData, lightingDataResult.Unwrap().get(),
        impl_->currentFrameHasEnvironmentLighting);
    if (frameUniformsResult.IsErr()) {
        return Result<void>::Err(std::move(frameUniformsResult).TakeError());
    }
    const auto frameUniforms = frameUniformsResult.Unwrap();
    auto bytes = std::as_bytes(std::span{&frameUniforms, 1});
    auto uploadResult = impl_->gpuRuntime->UploadBuffer(gpu_runtime::GpuBufferUploadRequest{
        .dst = impl_->frameUBO,
        .dstOffset = 0,
        .data = bytes,
        .debugName = "forward_frame_ubo",
    });
    if (uploadResult.IsErr()) {
        return Result<void>::Err(std::move(uploadResult).TakeError());
    }
    auto consumeResult = impl_->gpuRuntime->ConsumeUpload(uploadResult.Unwrap());
    if (consumeResult.IsErr()) {
        return Result<void>::Err(std::move(consumeResult).TakeError());
    }
    impl_->overlayMeshDrawsPublished = true;
    return Result<void>::Ok();
}

auto TraditionalGeometryBackend::BuildFrameGraph(ForwardFrameGraphContext& context)
    -> Result<void> {
    if (!context.frameResource.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Forward frame graph build requires an active RHI frame-resource context",
            duct::ErrorSubsystem::Rendering);
    }
    const rhi::AcquiredPresentationTarget* primaryTarget = nullptr;
    for (const auto& acquired : context.acquiredPresentationTargets) {
        if (acquired.target != context.runtime.primaryPresentationTarget) {
            continue;
        }
        if (primaryTarget != nullptr) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Forward frame graph build received duplicate primary target acquisitions",
                duct::ErrorSubsystem::Rendering);
        }
        primaryTarget = &acquired;
    }
    if (primaryTarget == nullptr) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Forward frame graph build requires the explicitly acquired primary target",
            duct::ErrorSubsystem::Rendering);
    }

    const auto targetWidth =
        impl_->hasRequestedSize ? impl_->requestedWidth : primaryTarget->info.width;
    const auto targetHeight =
        impl_->hasRequestedSize ? impl_->requestedHeight : primaryTarget->info.height;
    auto targetDesc = impl_->frameTargets.UpdateRenderTargets(
        targetWidth, targetHeight, primaryTarget->info.width, primaryTarget->info.height,
        primaryTarget->info.colorFormat);
    if (targetDesc.IsErr()) {
        return duct::PropagateError(std::move(targetDesc).TakeError(),
                                    "Forward acquired presentation target update failed");
    }
    auto targetResources = impl_->frameTargets.EnsurePersistentTargetsAndTonemap();
    if (targetResources.IsErr()) {
        return duct::PropagateError(std::move(targetResources).TakeError(),
                                    "Forward acquired presentation target resources failed");
    }

    auto& builder = context.frameGraph.GetBuilder();
    const auto frameResource = *context.frameResource;
    auto declarationResult = impl_->frameTargets.DeclareSceneTargets(builder);
    if (declarationResult.IsErr()) {
        return declarationResult;
    }
    const bool hasTransparentPass = !impl_->transparentDrawCommands.empty();
    const bool hasOverlayPasses = !impl_->overlayPasses.empty();
    const bool sceneDepthMustStore = hasTransparentPass || impl_->preserveSceneDepth;

    auto scenePassResult = builder.BeginPass(
        "scene_color", frame_graph::PassType::Graphics,
        [this, hasTransparentPass,
         sceneDepthMustStore](frame_graph::ExecuteContext& ctx) -> Result<void> {
            auto sceneColor = ctx.ResolveTexture(impl_->frameTargets.SceneColorResource(),
                                                 frame_graph::FrameAccessIntent::Write);
            if (sceneColor.IsErr()) {
                return duct::PropagateError(
                    std::move(sceneColor).TakeError(),
                    "Forward traditional geometry backend SceneColor resolve failed");
            }
            auto sceneDepth = ctx.ResolveTexture(impl_->frameTargets.SceneDepthResource(),
                                                 frame_graph::FrameAccessIntent::Write);
            if (sceneDepth.IsErr()) {
                return duct::PropagateError(
                    std::move(sceneDepth).TakeError(),
                    "Forward traditional geometry backend SceneDepth resolve failed");
            }
            const auto renderWidth = impl_->frameTargets.SceneColorWidth();
            const auto renderHeight = impl_->frameTargets.SceneColorHeight();

            rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
            renderingInfo.colorAttachment.target.texture = sceneColor.Unwrap();
            renderingInfo.colorAttachment.format = impl_->frameTargets.SceneColorFormat();
            renderingInfo.colorAttachment.clearColor = impl_->clearColor;
            if (hasTransparentPass) {
                renderingInfo.colorAttachment.finalState = rhi::ResourceState::ColorAttachment;
            } else {
                auto sceneColorFinalState =
                    ctx.ResolveAttachmentFinalState(impl_->frameTargets.SceneColorResource());
                if (sceneColorFinalState.IsErr()) {
                    return duct::PropagateError(std::move(sceneColorFinalState).TakeError(),
                                                "Forward traditional geometry backend SceneColor "
                                                "final state resolve failed");
                }
                renderingInfo.colorAttachment.finalState = sceneColorFinalState.Unwrap();
            }
            renderingInfo.renderWidth = renderWidth;
            renderingInfo.renderHeight = renderHeight;
            renderingInfo.hasDepth = true;
            renderingInfo.depthAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
            renderingInfo.depthAttachment.target.texture = sceneDepth.Unwrap();
            renderingInfo.depthAttachment.format = impl_->frameTargets.SceneDepthFormat();
            renderingInfo.depthAttachment.clearDepth = 1.0F;
            renderingInfo.depthAttachment.loadOp = rhi::LoadOp::Clear;
            renderingInfo.depthAttachment.storeOp =
                sceneDepthMustStore ? rhi::StoreOp::Store : rhi::StoreOp::DontCare;
            renderingInfo.depthAttachment.finalState = rhi::ResourceState::DepthWrite;
            renderingInfo.transitionPolicy = rhi::RenderingTransitionPolicy::External;

            auto renderBegin = ctx.commandList.BeginRendering(renderingInfo);
            if (renderBegin.IsErr())
                return renderBegin;

            // After BeginRendering succeeds, any failure must still close the
            // rendering scope before propagating, or the command list is left in
            // an open-pass state (Vulkan validation error / corrupt frame).
            auto failInPass = [&ctx](Result<void> r) -> Result<void> {
                if (r.IsErr()) {
                    (void)ctx.commandList.EndRendering();
                }
                return r;
            };

            rhi::Viewport viewport{
                0.0F, 0.0F, static_cast<float>(renderWidth), static_cast<float>(renderHeight),
                0.0F, 1.0F};
            auto vpSet = ctx.commandList.SetViewport(viewport);
            if (vpSet.IsErr())
                return failInPass(vpSet);

            rhi::ScissorRect scissor{0, 0, renderWidth, renderHeight};
            auto scSet = ctx.commandList.SetScissor(scissor);
            if (scSet.IsErr())
                return failInPass(scSet);

            if (!impl_->currentEnvironmentBindGroup.IsValid()) {
                return failInPass(
                    Result<void>::Err(ErrorCode::InvalidData,
                                      "Forward traditional geometry backend environment bind "
                                      "group was not resolved before rendering",
                                      duct::ErrorSubsystem::Rendering));
            }

            auto frameBind =
                ctx.commandList.SetBindGroup(0, impl_->pipelineLayout, impl_->frameBindGroup);
            if (frameBind.IsErr())
                return failInPass(frameBind);

            auto environmentBind = ctx.commandList.SetBindGroup(2, impl_->pipelineLayout,
                                                                impl_->currentEnvironmentBindGroup);
            if (environmentBind.IsErr())
                return failInPass(environmentBind);

            if (impl_->currentFrameDrawSkybox) {
                auto skyboxPipelineSet = ctx.commandList.SetPipeline(impl_->skyboxPipeline);
                if (skyboxPipelineSet.IsErr())
                    return failInPass(skyboxPipelineSet);

                auto skyboxDraw = ctx.commandList.Draw(3);
                if (skyboxDraw.IsErr())
                    return failInPass(skyboxDraw);
            }

            auto pipelineSet = ctx.commandList.SetPipeline(impl_->pipeline);
            if (pipelineSet.IsErr())
                return failInPass(pipelineSet);

            auto opaqueDraw = DrawForwardCommands(ctx.commandList, impl_->pipelineLayout,
                                                  impl_->opaqueDrawCommands);
            if (opaqueDraw.IsErr())
                return failInPass(opaqueDraw);

            auto alphaTestDraw = DrawForwardCommands(ctx.commandList, impl_->pipelineLayout,
                                                     impl_->alphaTestDrawCommands);
            if (alphaTestDraw.IsErr())
                return failInPass(alphaTestDraw);

            return ctx.commandList.EndRendering();
        });
    if (scenePassResult.IsErr()) {
        return scenePassResult;
    }
    auto sceneColorAttachment = builder.SetColorAttachment(impl_->frameTargets.SceneColorResource(),
                                                           rhi::LoadOp::Clear, rhi::StoreOp::Store);
    if (sceneColorAttachment.IsErr()) {
        return sceneColorAttachment;
    }
    auto sceneDepthAttachment = builder.SetDepthAttachment(
        impl_->frameTargets.SceneDepthResource(), rhi::LoadOp::Clear,
        sceneDepthMustStore ? rhi::StoreOp::Store : rhi::StoreOp::DontCare);
    if (sceneDepthAttachment.IsErr()) {
        return sceneDepthAttachment;
    }

    if (hasTransparentPass) {
        auto transparentPassResult = builder.BeginPass(
            "scene_transparent", frame_graph::PassType::Graphics,
            [this](frame_graph::ExecuteContext& ctx) -> Result<void> {
                auto sceneColor = ctx.ResolveTexture(impl_->frameTargets.SceneColorResource(),
                                                     frame_graph::FrameAccessIntent::Write);
                if (sceneColor.IsErr()) {
                    return duct::PropagateError(
                        std::move(sceneColor).TakeError(),
                        "Forward traditional geometry backend transparent SceneColor resolve "
                        "failed");
                }
                auto sceneDepth = ctx.ResolveTexture(impl_->frameTargets.SceneDepthResource(),
                                                     frame_graph::FrameAccessIntent::Read);
                if (sceneDepth.IsErr()) {
                    return duct::PropagateError(
                        std::move(sceneDepth).TakeError(),
                        "Forward traditional geometry backend transparent SceneDepth resolve "
                        "failed");
                }

                const auto renderWidth = impl_->frameTargets.SceneColorWidth();
                const auto renderHeight = impl_->frameTargets.SceneColorHeight();

                rhi::RenderingInfo renderingInfo;
                renderingInfo.colorAttachment.target.kind =
                    rhi::RenderingAttachmentTargetKind::Texture;
                renderingInfo.colorAttachment.target.texture = sceneColor.Unwrap();
                renderingInfo.colorAttachment.format = impl_->frameTargets.SceneColorFormat();
                renderingInfo.colorAttachment.loadOp = rhi::LoadOp::Load;
                renderingInfo.colorAttachment.storeOp = rhi::StoreOp::Store;
                auto sceneColorFinalState =
                    ctx.ResolveAttachmentFinalState(impl_->frameTargets.SceneColorResource());
                if (sceneColorFinalState.IsErr()) {
                    return duct::PropagateError(std::move(sceneColorFinalState).TakeError(),
                                                "Forward traditional geometry backend transparent "
                                                "SceneColor final state resolve failed");
                }
                renderingInfo.colorAttachment.finalState = sceneColorFinalState.Unwrap();
                renderingInfo.renderWidth = renderWidth;
                renderingInfo.renderHeight = renderHeight;
                renderingInfo.hasDepth = true;
                renderingInfo.depthAttachment.target.kind =
                    rhi::RenderingAttachmentTargetKind::Texture;
                renderingInfo.depthAttachment.target.texture = sceneDepth.Unwrap();
                renderingInfo.depthAttachment.format = impl_->frameTargets.SceneDepthFormat();
                renderingInfo.depthAttachment.loadOp = rhi::LoadOp::Load;
                renderingInfo.depthAttachment.storeOp = rhi::StoreOp::DontCare;
                renderingInfo.depthAttachment.finalState = rhi::ResourceState::DepthRead;
                renderingInfo.transitionPolicy = rhi::RenderingTransitionPolicy::External;

                auto renderBegin = ctx.commandList.BeginRendering(renderingInfo);
                if (renderBegin.IsErr())
                    return renderBegin;

                auto failInPass = [&ctx](Result<void> r) -> Result<void> {
                    if (r.IsErr()) {
                        (void)ctx.commandList.EndRendering();
                    }
                    return r;
                };

                rhi::Viewport viewport{
                    0.0F, 0.0F, static_cast<float>(renderWidth), static_cast<float>(renderHeight),
                    0.0F, 1.0F};
                auto vpSet = ctx.commandList.SetViewport(viewport);
                if (vpSet.IsErr())
                    return failInPass(vpSet);

                rhi::ScissorRect scissor{0, 0, renderWidth, renderHeight};
                auto scSet = ctx.commandList.SetScissor(scissor);
                if (scSet.IsErr())
                    return failInPass(scSet);

                if (!impl_->currentEnvironmentBindGroup.IsValid()) {
                    return failInPass(Result<void>::Err(
                        ErrorCode::InvalidData,
                        "Forward traditional geometry backend environment bind group was not "
                        "resolved before transparent rendering",
                        duct::ErrorSubsystem::Rendering));
                }

                auto frameBind =
                    ctx.commandList.SetBindGroup(0, impl_->pipelineLayout, impl_->frameBindGroup);
                if (frameBind.IsErr())
                    return failInPass(frameBind);

                auto environmentBind = ctx.commandList.SetBindGroup(
                    2, impl_->pipelineLayout, impl_->currentEnvironmentBindGroup);
                if (environmentBind.IsErr())
                    return failInPass(environmentBind);

                auto pipelineSet = ctx.commandList.SetPipeline(impl_->transparentPipeline);
                if (pipelineSet.IsErr())
                    return failInPass(pipelineSet);

                auto transparentDraw = DrawForwardCommands(ctx.commandList, impl_->pipelineLayout,
                                                           impl_->transparentDrawCommands);
                if (transparentDraw.IsErr())
                    return failInPass(transparentDraw);

                return ctx.commandList.EndRendering();
            });
        if (transparentPassResult.IsErr()) {
            return transparentPassResult;
        }
        auto transparentColorAttachment = builder.SetColorAttachment(
            impl_->frameTargets.SceneColorResource(), rhi::LoadOp::Load, rhi::StoreOp::Store);
        if (transparentColorAttachment.IsErr()) {
            return transparentColorAttachment;
        }
        auto transparentDepthAttachment = builder.SetDepthReadAttachment(
            impl_->frameTargets.SceneDepthResource(), rhi::LoadOp::Load, rhi::StoreOp::DontCare);
        if (transparentDepthAttachment.IsErr()) {
            return transparentDepthAttachment;
        }
    }

    std::optional<render::RenderOverlayFrameContext> overlayContext;
    if (hasOverlayPasses) {
        const bool overlayReadsSceneDepth = std::any_of(
            impl_->overlayPasses.begin(), impl_->overlayPasses.end(),
            [](const render::RenderOverlayPassDesc& desc) { return desc.readsSceneDepth; });
        if (overlayReadsSceneDepth && !impl_->preserveSceneDepth) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Forward traditional geometry backend overlay passes require preserveSceneDepth",
                duct::ErrorSubsystem::Rendering);
        }
        overlayContext.emplace(render::RenderOverlayFrameContext{
            .frameGraph = context.frameGraph,
            .sceneColorResource = impl_->frameTargets.SceneColorResource(),
            .sceneDepthResource = impl_->frameTargets.SceneDepthResource(),
            .sceneColorFormat = impl_->frameTargets.SceneColorFormat(),
            .sceneDepthFormat = impl_->frameTargets.SceneDepthFormat(),
            .viewportWidth = impl_->frameTargets.SceneColorWidth(),
            .viewportHeight = impl_->frameTargets.SceneColorHeight(),
            .frameSlot = frameResource.frameSlot,
            .framesInFlight = frameResource.framesInFlight,
            .viewMatrix = impl_->currentViewData.viewMatrix,
            .projectionMatrix = impl_->currentViewData.projectionMatrix,
            .viewProjectionMatrix = impl_->currentViewData.viewProjectionMatrix,
            .cameraPosition = impl_->currentViewData.cameraPosition,
        });
        for (std::size_t overlayIndex = 0; overlayIndex < impl_->overlayPasses.size();
             ++overlayIndex) {
            const auto& overlayDesc = impl_->overlayPasses[overlayIndex];
            if (std::find(overlayDesc.phases.begin(), overlayDesc.phases.end(),
                          render::RenderOverlayPhase::SceneColorBeforeTonemap) ==
                overlayDesc.phases.end()) {
                continue;
            }
            auto overlayResult = overlayDesc.pass->Build(
                *overlayContext, render::RenderOverlayPhase::SceneColorBeforeTonemap);
            if (overlayResult.IsErr()) {
                return duct::PropagateError(std::move(overlayResult).TakeError(),
                                            "Forward traditional geometry backend overlay pass '" +
                                                overlayDesc.id + "' failed");
            }
        }
    }

    auto tonemapResult =
        impl_->frameTargets.AddTonemapPass(context.frameGraph, frameResource, primaryTarget);
    if (tonemapResult.IsErr()) {
        return Result<void>::Err(std::move(tonemapResult).TakeError());
    }
    if (overlayContext.has_value()) {
        overlayContext->viewportColorResource = impl_->frameTargets.ViewportColorResource();
        overlayContext->viewportColorFormat = impl_->frameTargets.ViewportColorFormat();
        for (const auto& overlayDesc : impl_->overlayPasses) {
            if (std::find(overlayDesc.phases.begin(), overlayDesc.phases.end(),
                          render::RenderOverlayPhase::ViewportColorAfterTonemap) ==
                overlayDesc.phases.end()) {
                continue;
            }
            if (overlayContext->viewportColorResource == frame_graph::kInvalidResourceHandle) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "Forward post-tonemap overlays require ViewportTexture output",
                    duct::ErrorSubsystem::Rendering);
            }
            auto overlayResult = overlayDesc.pass->Build(
                *overlayContext, render::RenderOverlayPhase::ViewportColorAfterTonemap);
            if (overlayResult.IsErr()) {
                return duct::PropagateError(std::move(overlayResult).TakeError(),
                                            "Forward traditional geometry backend overlay pass '" +
                                                overlayDesc.id + "' failed");
            }
        }
    }
    return Result<void>::Ok();
}

auto TraditionalGeometryBackend::PreparePhysicalizedFrame(
    const frame_graph::FrameGraphPhysicalization& physicalization) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Forward traditional geometry backend is not initialized for physicalized frame",
            duct::ErrorSubsystem::Rendering);
    }
    const auto sceneColorResource = impl_->frameTargets.SceneColorResource();
    if (sceneColorResource == frame_graph::kInvalidResourceHandle) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Forward physicalized frame has no declared SceneColor resource",
                                 duct::ErrorSubsystem::Rendering);
    }
    const auto physicalSceneColor = physicalization.textureHandles.find(sceneColorResource);
    if (physicalSceneColor == physicalization.textureHandles.end() ||
        !physicalSceneColor->second.IsValid()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Forward physicalized frame did not produce a valid SceneColor texture",
            duct::ErrorSubsystem::Rendering);
    }
    return impl_->frameTargets.BindTonemapInput(physicalSceneColor->second);
}

void TraditionalGeometryBackend::EndFrame(bool submitted) noexcept {
    if (!impl_) {
        return;
    }
    impl_->frameTargets.EndFrame(submitted);
}

void TraditionalGeometryBackend::OnFramebufferResized(ForwardSceneRuntimeContext&,
                                                      std::uint32_t width, std::uint32_t height) {
    const std::uint32_t offscreenWidth = impl_->hasRequestedSize ? impl_->requestedWidth : width;
    const std::uint32_t offscreenHeight = impl_->hasRequestedSize ? impl_->requestedHeight : height;
    impl_->frameTargets.SetExtentsForResize(offscreenWidth, offscreenHeight, width, height);
}

void TraditionalGeometryBackend::Shutdown(ForwardSceneRuntimeContext&) {
    DestroyImpl();
}

auto TraditionalGeometryBackend::GetViewportColor() const noexcept -> rhi::TextureHandle {
    return impl_ ? impl_->frameTargets.ViewportColor() : rhi::TextureHandle{};
}

auto TraditionalGeometryBackend::GetViewportColorWidth() const noexcept -> std::uint32_t {
    return impl_ ? impl_->frameTargets.ViewportColorWidth() : 0;
}

auto TraditionalGeometryBackend::GetViewportColorHeight() const noexcept -> std::uint32_t {
    return impl_ ? impl_->frameTargets.ViewportColorHeight() : 0;
}

auto TraditionalGeometryBackend::GetViewportColorFormat() const noexcept -> rhi::Format {
    return impl_ ? impl_->frameTargets.ViewportColorFormat() : kForwardViewportColorFormat;
}

auto TraditionalGeometryBackend::GetViewportColorFrameGraphResource() const noexcept
    -> frame_graph::ResourceHandle {
    return impl_ ? impl_->frameTargets.ViewportColorResource()
                 : frame_graph::kInvalidResourceHandle;
}

auto TraditionalGeometryBackend::GetSceneColorFrameGraphResource() const noexcept
    -> frame_graph::ResourceHandle {
    return impl_ ? impl_->frameTargets.SceneColorResource() : frame_graph::kInvalidResourceHandle;
}

auto TraditionalGeometryBackend::GetSceneDepthFrameGraphResource() const noexcept
    -> frame_graph::ResourceHandle {
    return impl_ ? impl_->frameTargets.SceneDepthResource() : frame_graph::kInvalidResourceHandle;
}

auto TraditionalGeometryBackend::GetOverlayMeshDraws() const noexcept
    -> std::span<const render::RenderOverlayMeshDraw> {
    return impl_ && impl_->overlayMeshDrawsPublished
               ? std::span<const render::RenderOverlayMeshDraw>(impl_->overlayMeshDraws)
               : std::span<const render::RenderOverlayMeshDraw>{};
}

auto TraditionalGeometryBackend::GetFrameDiagnostics() const noexcept
    -> const ForwardPipelineFrameDiagnostics& {
    static const ForwardPipelineFrameDiagnostics kEmptyDiagnostics{};
    return impl_ ? impl_->frameDiagnostics : kEmptyDiagnostics;
}

auto TraditionalGeometryBackend::SetViewportRenderSize(std::uint32_t width, std::uint32_t height)
    -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "SetViewportRenderSize: render path is not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (width == 0 || height == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetViewportRenderSize: width and height must be non-zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto targetDesc = impl_->frameTargets.UpdateRenderTargets(
        width, height, impl_->frameTargets.SwapchainWidth(), impl_->frameTargets.SwapchainHeight(),
        impl_->frameTargets.SwapchainFormat());
    if (targetDesc.IsErr()) {
        return duct::PropagateError(std::move(targetDesc).TakeError(), "SetViewportRenderSize");
    }
    impl_->hasRequestedSize = true;
    impl_->requestedWidth = width;
    impl_->requestedHeight = height;
    auto targetResult = impl_->frameTargets.EnsurePersistentTargetsAndTonemap();
    if (targetResult.IsErr()) {
        return duct::PropagateError(std::move(targetResult).TakeError(), "SetViewportRenderSize");
    }
    return Result<void>::Ok();
}

auto TraditionalGeometryBackend::SetExternalCameraView(const scene::SceneCameraView& view)
    -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "SetExternalCameraView: render path is not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (impl_->cameraSource != ForwardCameraSource::ExternalSceneCameraView) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "SetExternalCameraView is only valid in ExternalSceneCameraView mode",
            duct::ErrorSubsystem::Rendering);
    }
    impl_->pendingExternalCameraView = view;
    return Result<void>::Ok();
}

auto TraditionalGeometryBackend::SetEnvironmentOverride(
    std::optional<ForwardEnvironmentOverride> environmentOverride) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "SetEnvironmentOverride: render path is not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (environmentOverride.has_value() && environmentOverride->environmentAssetId.IsNull()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetEnvironmentOverride requires a non-null environment asset id",
                                 duct::ErrorSubsystem::Rendering);
    }

    impl_->environmentOverride = environmentOverride;
    if (!environmentOverride.has_value() ||
        impl_->loadedEnvironmentOverrideAssetId != environmentOverride->environmentAssetId) {
        impl_->loadedEnvironmentOverrideAssetId = {};
        impl_->environmentOverrideHandle = {};
        impl_->environmentBindGroupOverride = {};
    }
    return Result<void>::Ok();
}

auto TraditionalGeometryBackend::SetClearColor(rhi::ClearColor clearColor) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "SetClearColor: render path is not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    impl_->clearColor = clearColor;
    impl_->frameTargets.SetSceneColorClearValue(clearColor);
    return Result<void>::Ok();
}

auto TraditionalGeometryBackend::ConfigureOverlayPasses(render::RenderOverlaySetDesc overlaySet)
    -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "ConfigureOverlayPasses: render path is not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto valid = ValidateOverlaySet(overlaySet, impl_->preserveSceneDepth);
    if (valid.IsErr()) {
        return valid;
    }
    impl_->overlayPasses = std::move(overlaySet.passes);
    return Result<void>::Ok();
}

void TraditionalGeometryBackend::ClearViewportRenderSize() noexcept {
    impl_->hasRequestedSize = false;
    impl_->requestedWidth = 0;
    impl_->requestedHeight = 0;
}

void TraditionalGeometryBackend::ClearOverlayPasses() noexcept {
    if (impl_) {
        impl_->overlayPasses.clear();
    }
}

} // namespace duct::render_pipeline_forward
