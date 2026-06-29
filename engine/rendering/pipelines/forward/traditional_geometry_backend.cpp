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
#include "engine/rendering/postprocess/tonemap_pass.h"
#include "engine/rendering/render_assets/material/standard_pbr_material.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_shader.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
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
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace duct::render_pipeline_forward {

static constexpr log::Category kLogCategory{"TraditionalGeometryBackend"};
static constexpr rhi::Format kSceneColorFormat = rhi::Format::R16G16B16A16_SFloat;
static constexpr rhi::Format kViewportColorFormat = rhi::Format::R8G8B8A8_UNorm;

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

static auto LoadShaderModule(rhi::RHIDevice& device, const shader::ShaderPackage& package,
                             const char* debugName) -> Result<rhi::ShaderHandle> {
    auto stage = shader::ToRhiShaderStage(package.stage);
    if (stage.IsErr()) {
        return Result<rhi::ShaderHandle>::Err(stage.GetError(), std::string(stage.GetMessage()));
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

static auto FindLayoutGroup(const shader::PipelineLayoutDescriptor& layout, std::string_view name)
    -> Result<const shader::PipelineLayoutGroup*> {
    auto it = std::find_if(
        layout.groups.begin(), layout.groups.end(),
        [name](const shader::PipelineLayoutGroup& group) { return group.group.value == name; });
    if (it == layout.groups.end()) {
        return Result<const shader::PipelineLayoutGroup*>::Err(
            ErrorCode::InvalidData,
            "shader reflection is missing required pipeline layout group: " + std::string(name));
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
    rhi::PipelineHandle skyboxPipeline;
    rhi::BufferHandle frameUBO;
    rhi::BindGroupHandle frameBindGroup;
    rhi::TextureHandle sceneColor;
    rhi::TextureHandle sceneDepth;
    frame_graph::ResourceHandle sceneColorResource = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle sceneDepthResource = frame_graph::kInvalidResourceHandle;
    postprocess::TonemapPassResources tonemapResources;
    std::vector<std::byte> tonemapVertSpirv;
    std::vector<std::byte> tonemapFragSpirv;

    ForwardViewportOutput output = ForwardViewportOutput::Swapchain;
    ForwardCameraSource cameraSource = ForwardCameraSource::EcsWorldCamera;
    ForwardEnvironmentPolicy environmentPolicy = ForwardEnvironmentPolicy::RequireActiveEnvironment;
    std::optional<scene::SceneCameraView> pendingExternalCameraView;
    rhi::TextureHandle viewportColor;
    frame_graph::ResourceHandle viewportColorResource = frame_graph::kInvalidResourceHandle;
    std::uint32_t viewportColorWidth = 0;
    std::uint32_t viewportColorHeight = 0;

    std::unique_ptr<scene_renderer::RenderCameraSystem> renderCameraSystem;
    std::unique_ptr<scene_renderer::CullingSystem> cullingSystem;
    std::unique_ptr<scene_renderer::SceneRenderer> sceneRenderer;
    std::unique_ptr<render_residency::RenderResidencyManager> residency;
    std::unique_ptr<scene_renderer::RenderEnvironmentSystem> renderEnvironmentSystem;
    std::unique_ptr<scene_renderer::RenderLightingSystem> renderLightingSystem;
    std::vector<ForwardDrawCommand> frameDrawCommands;
    rhi::BindGroupHandle currentEnvironmentBindGroup;
    bool currentFrameHasEnvironment = false;
    ForwardPipelineFrameDiagnostics frameDiagnostics;

    ecs::EntityHandle previewMeshEntity = ecs::EntityHandle::Null();
    ecs::EntityHandle previewCameraEntity = ecs::EntityHandle::Null();
    ecs::EntityHandle previewLightEntity = ecs::EntityHandle::Null();
    std::uint32_t fbWidth = 0;
    std::uint32_t fbHeight = 0;
    rhi::Format fbFormat = rhi::Format::Undefined;
    // Optional editor override: when set, the offscreen targets (SceneColor /
    // SceneDepth / ViewportColor) follow this size instead of the swapchain
    // extent. Runtime "scene" mode leaves it unset (behaviour unchanged).
    bool hasRequestedSize = false;
    std::uint32_t requestedWidth = 0;
    std::uint32_t requestedHeight = 0;
    std::uint32_t sceneColorWidth = 0;
    std::uint32_t sceneColorHeight = 0;
    rhi::Format sceneColorFormat = kSceneColorFormat;
    rhi::Format sceneDepthFormat = rhi::Format::Undefined;
    std::uint32_t sceneDepthWidth = 0;
    std::uint32_t sceneDepthHeight = 0;
    bool previewBootstrapped = false;
    resource::ResourceHandle<resource::MeshResource> sampleMeshHandle;
    resource::ResourceHandle<resource::TextureResource> sampleTextureHandle;
    resource::ResourceHandle<resource::MaterialResource> sampleMaterialHandle;
    resource::ResourceHandle<resource::TextureResource> brdfLutHandle;
};

[[nodiscard]] auto IssueAlreadyCompletedRuntimeTokenForIdleOrSynchronousWork(
    auto& impl, const char* debugName)
    -> Result<rhi::GpuRetirementToken> {
    if (impl.gpuRuntime == nullptr) {
        return Result<rhi::GpuRetirementToken>::Err(
            ErrorCode::InvalidData,
            "Forward traditional geometry backend: missing GpuRuntime for resource retirement");
    }
    return impl.gpuRuntime->GetDevice()
        .IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
            rhi::GpuQueueClass::Graphics, debugName);
}

[[nodiscard]] auto RetireTextureWithToken(auto& impl, rhi::TextureHandle handle,
                                          rhi::GpuRetirementToken token) -> Result<void> {
    if (!handle.IsValid()) {
        return Result<void>::Ok();
    }
    auto retired = impl.gpuRuntime->RetireTexture(handle, token);
    if (retired.IsErr()) {
        return retired;
    }
    impl.gpuRuntime->CollectRetired();
    return Result<void>::Ok();
}

[[nodiscard]] auto RetireTextureAfterAlreadyCompletedWork(auto& impl, rhi::TextureHandle handle,
                                                          const char* debugName) -> Result<void> {
    if (!handle.IsValid()) {
        return Result<void>::Ok();
    }
    auto token = IssueAlreadyCompletedRuntimeTokenForIdleOrSynchronousWork(impl, debugName);
    if (token.IsErr()) {
        return Result<void>::Err(token.GetError(), std::string(token.GetMessage()));
    }
    return RetireTextureWithToken(impl, handle, token.Unwrap());
}

[[nodiscard]] auto RetireBufferWithToken(auto& impl, rhi::BufferHandle handle,
                                         rhi::GpuRetirementToken token) -> Result<void> {
    if (!handle.IsValid()) {
        return Result<void>::Ok();
    }
    auto retired = impl.gpuRuntime->RetireBuffer(handle, token);
    if (retired.IsErr()) {
        return retired;
    }
    impl.gpuRuntime->CollectRetired();
    return Result<void>::Ok();
}

[[nodiscard]] auto RetireBufferAfterAlreadyCompletedWork(auto& impl, rhi::BufferHandle handle,
                                                         const char* debugName) -> Result<void> {
    if (!handle.IsValid()) {
        return Result<void>::Ok();
    }
    auto token = IssueAlreadyCompletedRuntimeTokenForIdleOrSynchronousWork(impl, debugName);
    if (token.IsErr()) {
        return Result<void>::Err(token.GetError(), std::string(token.GetMessage()));
    }
    return RetireBufferWithToken(impl, handle, token.Unwrap());
}

[[nodiscard]] auto RetireBindGroupWithToken(auto& impl, rhi::BindGroupHandle handle,
                                            rhi::GpuRetirementToken token) -> Result<void> {
    if (!handle.IsValid()) {
        return Result<void>::Ok();
    }
    auto retired = impl.gpuRuntime->RetireBindGroup(handle, token);
    if (retired.IsErr()) {
        return retired;
    }
    impl.gpuRuntime->CollectRetired();
    return Result<void>::Ok();
}

[[nodiscard]] auto RetireBindGroupAfterAlreadyCompletedWork(auto& impl,
                                                            rhi::BindGroupHandle handle,
                                                            const char* debugName) -> Result<void> {
    if (!handle.IsValid()) {
        return Result<void>::Ok();
    }
    auto token = IssueAlreadyCompletedRuntimeTokenForIdleOrSynchronousWork(impl, debugName);
    if (token.IsErr()) {
        return Result<void>::Err(token.GetError(), std::string(token.GetMessage()));
    }
    return RetireBindGroupWithToken(impl, handle, token.Unwrap());
}

[[nodiscard]] auto RetireTonemapResourcesWithToken(auto& impl, rhi::GpuRetirementToken token)
    -> Result<void> {
    auto retired =
        postprocess::DestroyTonemapPassResources(*impl.gpuRuntime, impl.tonemapResources, token);
    if (retired.IsErr()) {
        return retired;
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto RetireTonemapResourcesAfterAlreadyCompletedWork(auto& impl,
                                                                   const char* debugName)
    -> Result<void> {
    auto token = IssueAlreadyCompletedRuntimeTokenForIdleOrSynchronousWork(impl, debugName);
    if (token.IsErr()) {
        return Result<void>::Err(token.GetError(), std::string(token.GetMessage()));
    }
    return RetireTonemapResourcesWithToken(impl, token.Unwrap());
}

void RetireTextureOrFatal(auto& impl, rhi::TextureHandle handle, const char* debugName) noexcept {
    auto retired = RetireTextureAfterAlreadyCompletedWork(impl, handle, debugName);
    if (retired.IsErr()) {
        Fatal("TraditionalGeometryBackend", retired.GetMessage());
    }
}

void RetireBufferOrFatal(auto& impl, rhi::BufferHandle handle, const char* debugName) noexcept {
    auto retired = RetireBufferAfterAlreadyCompletedWork(impl, handle, debugName);
    if (retired.IsErr()) {
        Fatal("TraditionalGeometryBackend", retired.GetMessage());
    }
}

void RetireBindGroupOrFatal(auto& impl, rhi::BindGroupHandle handle,
                            const char* debugName) noexcept {
    auto retired = RetireBindGroupAfterAlreadyCompletedWork(impl, handle, debugName);
    if (retired.IsErr()) {
        Fatal("TraditionalGeometryBackend", retired.GetMessage());
    }
}

void RetireTonemapResourcesOrFatal(auto& impl, const char* debugName) noexcept {
    auto retired = RetireTonemapResourcesAfterAlreadyCompletedWork(impl, debugName);
    if (retired.IsErr()) {
        Fatal("TraditionalGeometryBackend", retired.GetMessage());
    }
}

template <typename ResourceT>
auto LoadRegisteredResource(auto& impl, core::AssetId assetId, std::string_view label)
    -> Result<resource::ResourceHandle<ResourceT>> {
    auto typeResult = impl.assetRegistry->GetRegisteredTypeHash(assetId);
    if (typeResult.IsErr()) {
        return Result<resource::ResourceHandle<ResourceT>>::Err(
            typeResult.GetError(), std::string(label) + " asset is not registered: " +
                                       std::string(typeResult.GetMessage()));
    }
    if (typeResult.Unwrap() != resource::ResourceTraits<ResourceT>::GetTypeHash()) {
        return Result<resource::ResourceHandle<ResourceT>>::Err(
            ErrorCode::ResourceTypeMismatch,
            std::string(label) + " asset is registered with the wrong type");
    }

    auto pathResult = impl.assetRegistry->GetPath(assetId);
    if (pathResult.IsErr()) {
        return Result<resource::ResourceHandle<ResourceT>>::Err(
            pathResult.GetError(), std::string(label) + " asset path lookup failed: " +
                                       std::string(pathResult.GetMessage()));
    }

    auto loadResult = impl.resourceRegistry->template Load<ResourceT>(pathResult.Unwrap());
    if (loadResult.IsErr()) {
        return Result<resource::ResourceHandle<ResourceT>>::Err(
            loadResult.GetError(),
            std::string(label) + " resource load failed: " + std::string(loadResult.GetMessage()));
    }
    return Result<resource::ResourceHandle<ResourceT>>::Ok(loadResult.Unwrap());
}

auto EnsurePreviewSampleResourcesLoaded(auto& impl) -> Result<void> {
    if (impl.sampleMeshHandle.IsNull() ||
        !impl.resourceRegistry->template IsValid<resource::MeshResource>(impl.sampleMeshHandle)) {
        auto loadResult = LoadRegisteredResource<resource::MeshResource>(
            impl, scene_renderer::kPreviewMeshAssetId, "Forward traditional geometry backend mesh");
        if (loadResult.IsErr()) {
            return Result<void>::Err(loadResult.GetError(), std::string(loadResult.GetMessage()));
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
            return Result<void>::Err(loadResult.GetError(), std::string(loadResult.GetMessage()));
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
            return Result<void>::Err(loadResult.GetError(), std::string(loadResult.GetMessage()));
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
        return Result<resource::ResourceHandle<resource::TextureResource>>::Err(
            typeResult.GetError(),
            "BRDF LUT asset is not registered: " + std::string(typeResult.GetMessage()));
    }
    if (typeResult.Unwrap() != resource::ResourceTraits<resource::TextureResource>::GetTypeHash()) {
        return Result<resource::ResourceHandle<resource::TextureResource>>::Err(
            ErrorCode::ResourceTypeMismatch, "BRDF LUT asset is registered with the wrong type");
    }

    auto pathResult = impl.assetRegistry->GetPath(scene_renderer::kBrdfLutAssetId);
    if (pathResult.IsErr()) {
        return Result<resource::ResourceHandle<resource::TextureResource>>::Err(
            pathResult.GetError(),
            "BRDF LUT asset path lookup failed: " + std::string(pathResult.GetMessage()));
    }

    auto loadResult =
        impl.resourceRegistry->template Load<resource::TextureResource>(pathResult.Unwrap());
    if (loadResult.IsErr()) {
        return Result<resource::ResourceHandle<resource::TextureResource>>::Err(
            loadResult.GetError(),
            "BRDF LUT resource load failed: " + std::string(loadResult.GetMessage()));
    }
    impl.brdfLutHandle = loadResult.Unwrap();
    return Result<resource::ResourceHandle<resource::TextureResource>>::Ok(impl.brdfLutHandle);
}

auto ResolveEnvironmentForFrame(auto& impl) -> Result<void> {
    auto environmentDataResult =
        impl.world->template GetSingleton<scene_renderer::RenderEnvironmentData>();
    if (environmentDataResult.IsErr()) {
        return Result<void>::Err(
            environmentDataResult.GetError(),
            "Forward traditional geometry backend missing RenderEnvironmentData");
    }
    const auto& environmentData = environmentDataResult.Unwrap().get();
    impl.currentFrameHasEnvironment = false;

    if (!environmentData.hasEnvironment) {
        if (environmentData.status ==
            scene_renderer::RenderEnvironmentStatus::MultipleActiveEnvironments) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Forward traditional geometry backend has multiple active "
                                     "EnvironmentComponent instances");
        }
        if (environmentData.status == scene_renderer::RenderEnvironmentStatus::NullEnvironmentRef) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Forward traditional geometry backend has an active "
                                     "EnvironmentComponent with a null "
                                     "environment reference");
        }
        if (environmentData.status != scene_renderer::RenderEnvironmentStatus::NoEnvironment) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Forward traditional geometry backend environment state is "
                                     "inconsistent with the environment status");
        }

        if (impl.environmentPolicy == ForwardEnvironmentPolicy::RequireActiveEnvironment) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Forward traditional geometry backend requires an active EnvironmentComponent");
        }

        ++impl.frameDiagnostics.allowedNoEnvironmentUseCount;
        auto inertResult = impl.residency->GetInertEnvironment(
            render_residency::EnvironmentResidencyPolicy::AllowNoEnvironment);
        if (inertResult.IsErr()) {
            return Result<void>::Err(
                inertResult.GetError(),
                "Forward traditional geometry backend inert environment failed: " +
                    std::string(inertResult.GetMessage()));
        }
        impl.currentEnvironmentBindGroup = inertResult.Unwrap().get().bindGroup;
        return Result<void>::Ok();
    }

    auto environmentHandleResult =
        scene_renderer::FindLoadedResourceRef<resource::EnvironmentResource>(
            environmentData.environment, *impl.assetRegistry, *impl.resourceRegistry);
    if (environmentHandleResult.IsErr()) {
        return Result<void>::Err(
            environmentHandleResult.GetError(),
            "Forward traditional geometry backend environment resolve failed: " +
                std::string(environmentHandleResult.GetMessage()));
    }
    auto environmentHandle = environmentHandleResult.Unwrap();

    auto environmentResult = impl.resourceRegistry->Get(environmentHandle);
    if (environmentResult.IsErr()) {
        return Result<void>::Err(
            environmentResult.GetError(),
            "Forward traditional geometry backend environment resource lookup failed: " +
                std::string(environmentResult.GetMessage()));
    }

    auto brdfHandleResult = EnsureBrdfLutLoaded(impl);
    if (brdfHandleResult.IsErr()) {
        return Result<void>::Err(brdfHandleResult.GetError(),
                                 std::string(brdfHandleResult.GetMessage()));
    }
    auto brdfResourceResult = impl.resourceRegistry->Get(brdfHandleResult.Unwrap());
    if (brdfResourceResult.IsErr()) {
        return Result<void>::Err(brdfResourceResult.GetError(),
                                 "Forward traditional geometry backend BRDF LUT lookup failed: " +
                                     std::string(brdfResourceResult.GetMessage()));
    }

    auto brdfTextureResult = impl.residency->GetOrUploadTexture(
        brdfHandleResult.Unwrap(), brdfResourceResult.Unwrap(),
        render_residency::TextureResidencyPolicy{
            .slot = resource::MaterialTextureSlot::MetallicRoughness,
            .colorSpace = resource::MaterialColorSpace::Linear,
        });
    if (brdfTextureResult.IsErr()) {
        return Result<void>::Err(
            brdfTextureResult.GetError(),
            "Forward traditional geometry backend BRDF LUT GPU upload failed: " +
                std::string(brdfTextureResult.GetMessage()));
    }

    auto environmentEntryResult = impl.residency->GetOrUploadEnvironment(
        environmentHandle, environmentResult.Unwrap().get(), brdfTextureResult.Unwrap().get());
    if (environmentEntryResult.IsErr()) {
        return Result<void>::Err(
            environmentEntryResult.GetError(),
            "Forward traditional geometry backend environment GPU upload failed: " +
                std::string(environmentEntryResult.GetMessage()));
    }
    impl.currentEnvironmentBindGroup = environmentEntryResult.Unwrap().get().bindGroup;
    impl.currentFrameHasEnvironment = true;
    return Result<void>::Ok();
}

auto ResolveForwardTexture(auto& impl,
                           const resource::ResourceRef<resource::TextureResource>& textureRef,
                           const render_residency::TextureResidencyRecord& fallbackEntry,
                           resource::MaterialTextureSlot slot, const char* role)
    -> Result<const render_residency::TextureResidencyRecord*> {
    if (textureRef.IsNull()) {
        return Result<const render_residency::TextureResidencyRecord*>::Ok(&fallbackEntry);
    }

    auto textureHandleResult = scene_renderer::FindLoadedResourceRef<resource::TextureResource>(
        textureRef, *impl.assetRegistry, *impl.resourceRegistry);
    if (textureHandleResult.IsErr()) {
        return Result<const render_residency::TextureResidencyRecord*>::Err(
            textureHandleResult.GetError(),
            "Forward traditional geometry backend " + std::string(role) +
                " texture resolve failed: " + std::string(textureHandleResult.GetMessage()));
    }
    auto textureHandle = textureHandleResult.Unwrap();

    auto textureResult =
        impl.resourceRegistry->template Get<resource::TextureResource>(textureHandle);
    if (textureResult.IsErr()) {
        return Result<const render_residency::TextureResidencyRecord*>::Err(
            textureResult.GetError(),
            "Forward traditional geometry backend " + std::string(role) +
                " texture lookup failed: " + std::string(textureResult.GetMessage()));
    }

    auto colorSpaceResult = render_assets::material::ExpectedStandardPBRTextureColorSpace(slot);
    if (colorSpaceResult.IsErr()) {
        return Result<const render_residency::TextureResidencyRecord*>::Err(
            colorSpaceResult.GetError(),
            "Forward traditional geometry backend " + std::string(role) +
                " texture policy failed: " + std::string(colorSpaceResult.GetMessage()));
    }

    auto uploadResult =
        impl.residency->GetOrUploadTexture(textureHandle, textureResult.Unwrap().get(),
                                           render_residency::TextureResidencyPolicy{
                                               .slot = slot,
                                               .colorSpace = colorSpaceResult.Unwrap(),
                                           });
    if (uploadResult.IsErr()) {
        return Result<const render_residency::TextureResidencyRecord*>::Err(
            uploadResult.GetError(),
            "Forward traditional geometry backend " + std::string(role) +
                " texture upload failed: " + std::string(uploadResult.GetMessage()));
    }
    return Result<const render_residency::TextureResidencyRecord*>::Ok(
        &uploadResult.Unwrap().get());
}

auto ResolveForwardMaterial(
    auto& impl, const scene_renderer::RenderItem& item,
    const render_residency::TextureResidencyRecord& fallbackAlbedo,
    const render_residency::TextureResidencyRecord& fallbackNormal,
    const render_residency::TextureResidencyRecord& fallbackMetallicRoughness,
    const render_residency::TextureResidencyRecord& fallbackEmissive)
    -> Result<const render_residency::MaterialResidencyRecord*> {
    if (item.resolvedMaterial.IsNull()) {
        return Result<const render_residency::MaterialResidencyRecord*>::Err(
            ErrorCode::InvalidData,
            "Forward traditional geometry backend RenderItem is missing resolvedMaterial");
    }

    auto materialResult =
        impl.resourceRegistry->template Get<resource::MaterialResource>(item.resolvedMaterial);
    if (materialResult.IsErr()) {
        return Result<const render_residency::MaterialResidencyRecord*>::Err(
            materialResult.GetError(),
            "Forward traditional geometry backend material lookup failed for RenderItem: " +
                std::string(materialResult.GetMessage()));
    }
    const auto& material = materialResult.Unwrap().get();
    auto materialValidation = render_assets::material::ValidateForwardStandardPBRMaterial(material);
    if (materialValidation.IsErr()) {
        return Result<const render_residency::MaterialResidencyRecord*>::Err(
            materialValidation.GetError(),
            "Forward traditional geometry backend material validation failed: " +
                std::string(materialValidation.GetMessage()));
    }

    auto albedo = ResolveForwardTexture(impl, material.GetAlbedoMap(), fallbackAlbedo,
                                        resource::MaterialTextureSlot::BaseColor, "albedo");
    if (albedo.IsErr()) {
        return Result<const render_residency::MaterialResidencyRecord*>::Err(
            albedo.GetError(), std::string(albedo.GetMessage()));
    }
    auto normal = ResolveForwardTexture(impl, material.GetNormalMap(), fallbackNormal,
                                        resource::MaterialTextureSlot::Normal, "normal");
    if (normal.IsErr()) {
        return Result<const render_residency::MaterialResidencyRecord*>::Err(
            normal.GetError(), std::string(normal.GetMessage()));
    }
    auto metallicRoughness = ResolveForwardTexture(
        impl, material.GetMetallicRoughnessMap(), fallbackMetallicRoughness,
        resource::MaterialTextureSlot::MetallicRoughness, "metallic-roughness");
    if (metallicRoughness.IsErr()) {
        return Result<const render_residency::MaterialResidencyRecord*>::Err(
            metallicRoughness.GetError(), std::string(metallicRoughness.GetMessage()));
    }
    auto emissive = ResolveForwardTexture(impl, material.GetEmissiveMap(), fallbackEmissive,
                                          resource::MaterialTextureSlot::Emissive, "emissive");
    if (emissive.IsErr()) {
        return Result<const render_residency::MaterialResidencyRecord*>::Err(
            emissive.GetError(), std::string(emissive.GetMessage()));
    }

    auto uploadResult = impl.residency->GetOrUploadMaterial(
        item.resolvedMaterial, material, *albedo.Unwrap(), *normal.Unwrap(),
        *metallicRoughness.Unwrap(), *emissive.Unwrap());
    if (uploadResult.IsErr()) {
        return Result<const render_residency::MaterialResidencyRecord*>::Err(
            uploadResult.GetError(),
            "Forward traditional geometry backend material upload failed: " +
                std::string(uploadResult.GetMessage()));
    }
    return Result<const render_residency::MaterialResidencyRecord*>::Ok(
        &uploadResult.Unwrap().get());
}

auto BuildForwardDrawCommandsFromRenderItems(auto& impl) -> Result<void> {
    impl.frameDrawCommands.clear();

    const auto& batch = impl.sceneRenderer->GetRenderItemBatch();
    const auto items = batch.GetItems();
    if (items.empty()) {
        return Result<void>::Ok();
    }

    auto fallbackAlbedoResource = render_assets::material::MakeStandardPBRFallbackTexture(
        resource::MaterialTextureSlot::BaseColor);
    if (fallbackAlbedoResource.IsErr()) {
        return Result<void>::Err(fallbackAlbedoResource.GetError(),
                                 std::string(fallbackAlbedoResource.GetMessage()));
    }
    auto fallbackNormalResource = render_assets::material::MakeStandardPBRFallbackTexture(
        resource::MaterialTextureSlot::Normal);
    if (fallbackNormalResource.IsErr()) {
        return Result<void>::Err(fallbackNormalResource.GetError(),
                                 std::string(fallbackNormalResource.GetMessage()));
    }
    auto fallbackMrResource = render_assets::material::MakeStandardPBRFallbackTexture(
        resource::MaterialTextureSlot::MetallicRoughness);
    if (fallbackMrResource.IsErr()) {
        return Result<void>::Err(fallbackMrResource.GetError(),
                                 std::string(fallbackMrResource.GetMessage()));
    }
    auto fallbackEmissiveResource = render_assets::material::MakeStandardPBRFallbackTexture(
        resource::MaterialTextureSlot::Emissive);
    if (fallbackEmissiveResource.IsErr()) {
        return Result<void>::Err(fallbackEmissiveResource.GetError(),
                                 std::string(fallbackEmissiveResource.GetMessage()));
    }

    auto fallbackAlbedoResult = impl.residency->CreateExplicitTextureEntry(
        fallbackAlbedoResource.Unwrap(), "forward_standard_pbr_fallback_base_color",
        resource::MaterialTextureSlot::BaseColor);
    if (fallbackAlbedoResult.IsErr()) {
        return Result<void>::Err(
            fallbackAlbedoResult.GetError(),
            "Forward traditional geometry backend albedo fallback texture failed: " +
                std::string(fallbackAlbedoResult.GetMessage()));
    }
    const auto& fallbackAlbedo = fallbackAlbedoResult.Unwrap().get();

    auto fallbackNormalResult = impl.residency->CreateExplicitTextureEntry(
        fallbackNormalResource.Unwrap(), "forward_standard_pbr_fallback_normal",
        resource::MaterialTextureSlot::Normal);
    if (fallbackNormalResult.IsErr()) {
        return Result<void>::Err(
            fallbackNormalResult.GetError(),
            "Forward traditional geometry backend normal fallback texture failed: " +
                std::string(fallbackNormalResult.GetMessage()));
    }
    const auto& fallbackNormal = fallbackNormalResult.Unwrap().get();

    auto fallbackMrResult = impl.residency->CreateExplicitTextureEntry(
        fallbackMrResource.Unwrap(), "forward_standard_pbr_fallback_metallic_roughness",
        resource::MaterialTextureSlot::MetallicRoughness);
    if (fallbackMrResult.IsErr()) {
        return Result<void>::Err(
            fallbackMrResult.GetError(),
            "Forward traditional geometry backend metallic-roughness fallback texture failed: " +
                std::string(fallbackMrResult.GetMessage()));
    }
    const auto& fallbackMetallicRoughness = fallbackMrResult.Unwrap().get();

    auto fallbackEmissiveResult = impl.residency->CreateExplicitTextureEntry(
        fallbackEmissiveResource.Unwrap(), "forward_standard_pbr_fallback_emissive",
        resource::MaterialTextureSlot::Emissive);
    if (fallbackEmissiveResult.IsErr()) {
        return Result<void>::Err(
            fallbackEmissiveResult.GetError(),
            "Forward traditional geometry backend emissive fallback texture failed: " +
                std::string(fallbackEmissiveResult.GetMessage()));
    }
    const auto& fallbackEmissive = fallbackEmissiveResult.Unwrap().get();

    impl.frameDrawCommands.reserve(items.size());
    for (const auto& item : items) {
        if (item.kind != scene_renderer::RenderItemKind::StaticMesh) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Forward traditional geometry backend only supports static mesh RenderItems");
        }
        if (item.visibility != scene_renderer::VisibilityClassification::Visible) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Forward traditional geometry backend received a non-visible RenderItem");
        }
        if (item.resolvedMesh.IsNull()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Forward traditional geometry backend RenderItem is missing resolvedMesh");
        }
        if (item.indexCount == 0) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Forward traditional geometry backend RenderItem has zero indexCount");
        }

        auto meshResult =
            impl.resourceRegistry->template Get<resource::MeshResource>(item.resolvedMesh);
        if (meshResult.IsErr()) {
            return Result<void>::Err(
                meshResult.GetError(),
                "Forward traditional geometry backend mesh lookup failed for RenderItem: " +
                    std::string(meshResult.GetMessage()));
        }
        const auto& mesh = meshResult.Unwrap().get();
        auto meshGpuResult = impl.residency->GetOrUploadMesh(item.resolvedMesh, mesh);
        if (meshGpuResult.IsErr()) {
            return Result<void>::Err(
                meshGpuResult.GetError(),
                "Forward traditional geometry backend mesh GPU upload failed for RenderItem: " +
                    std::string(meshGpuResult.GetMessage()));
        }
        const auto& meshGpu = meshGpuResult.Unwrap().get();

        auto materialResult = ResolveForwardMaterial(impl, item, fallbackAlbedo, fallbackNormal,
                                                     fallbackMetallicRoughness, fallbackEmissive);
        if (materialResult.IsErr()) {
            return Result<void>::Err(materialResult.GetError(),
                                     std::string(materialResult.GetMessage()));
        }
        const auto* material = materialResult.Unwrap();

        impl.frameDrawCommands.push_back(ForwardDrawCommand{
            .vertexBuffer = meshGpu.vertexBuffer,
            .indexBuffer = meshGpu.indexBuffer,
            .firstIndex = item.firstIndex,
            .indexCount = item.indexCount,
            .vertexOffset = 0,
            .model = item.worldFromLocal,
            .materialBindGroup = material->bindGroup,
        });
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
        return Result<void>::Err(
            meshEntityResult.GetError(),
            "Forward traditional geometry backend: failed to create mesh entity: " +
                std::string(meshEntityResult.GetMessage()));
    }
    auto meshEntity = meshEntityResult.Unwrap();
    impl.previewMeshEntity = meshEntity;
    auto transformResult = impl.world->GetComponent<scene::Transform>(meshEntity);
    if (transformResult.IsErr()) {
        return Result<void>::Err(
            transformResult.GetError(),
            "Forward traditional geometry backend mesh entity missing Transform: " +
                std::string(transformResult.GetMessage()));
    }
    transformResult.Unwrap().get().position = duct::math::float3{0.0F, 0.0F, 0.0F};

    auto& meshRenderer = impl.world->AddComponent<scene::MeshRenderer>(meshEntity).Unwrap().get();
    meshRenderer.meshRef.assetId = scene_renderer::kPreviewMeshAssetId;
    meshRenderer.materialRef.assetId = scene_renderer::kPreviewMaterialAssetId;
    meshRenderer.visible = true;

    auto cameraEntityResult = impl.sceneWorld->CreateEntity();
    if (cameraEntityResult.IsErr()) {
        return Result<void>::Err(
            cameraEntityResult.GetError(),
            "Forward traditional geometry backend: failed to create camera entity: " +
                std::string(cameraEntityResult.GetMessage()));
    }
    auto cameraEntity = cameraEntityResult.Unwrap();
    impl.previewCameraEntity = cameraEntity;
    auto cameraTransformResult = impl.world->GetComponent<scene::Transform>(cameraEntity);
    if (cameraTransformResult.IsErr()) {
        return Result<void>::Err(
            cameraTransformResult.GetError(),
            "Forward traditional geometry backend camera entity missing Transform: " +
                std::string(cameraTransformResult.GetMessage()));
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
        return Result<void>::Err(
            lightEntityResult.GetError(),
            "Forward traditional geometry backend: failed to create light entity: " +
                std::string(lightEntityResult.GetMessage()));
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

void DestroySceneColor(auto& impl) noexcept {
    if (impl.gpuRuntime != nullptr && impl.sceneColor.IsValid()) {
        RetireTextureOrFatal(impl, impl.sceneColor, "forward_scene_color_destroy");
        impl.sceneColor.Reset();
    }
    impl.sceneColorWidth = 0;
    impl.sceneColorHeight = 0;
}

void DestroySceneDepth(auto& impl) noexcept {
    if (impl.gpuRuntime != nullptr && impl.sceneDepth.IsValid()) {
        RetireTextureOrFatal(impl, impl.sceneDepth, "forward_scene_depth_destroy");
        impl.sceneDepth.Reset();
    }
    impl.sceneDepthWidth = 0;
    impl.sceneDepthHeight = 0;
}

auto EnsureSceneColor(auto& impl) -> Result<void> {
    if (impl.fbWidth == 0 || impl.fbHeight == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SceneColor: swapchain extent must be non-zero");
    }
    if (impl.sceneColor.IsValid() && impl.sceneColorWidth == impl.fbWidth &&
        impl.sceneColorHeight == impl.fbHeight && impl.sceneColorFormat == kSceneColorFormat) {
        return Result<void>::Ok();
    }

    if (impl.sceneColor.IsValid()) {
        impl.device->WaitIdle();
        DestroySceneColor(impl);
    }

    rhi::TextureDesc desc;
    desc.width = impl.fbWidth;
    desc.height = impl.fbHeight;
    desc.format = kSceneColorFormat;
    desc.dimension = rhi::TextureDimension::Texture2D;
    desc.usage = rhi::TextureUsage::ColorAttachment | rhi::TextureUsage::Sampled;
    desc.debugName = "forward_scene_color";

    auto textureResult = impl.gpuRuntime->CreateTexture(desc);
    if (textureResult.IsErr()) {
        return Result<void>::Err(textureResult.GetError(),
                                 "SceneColor: " + std::string(textureResult.GetMessage()));
    }
    impl.sceneColor = textureResult.Unwrap();
    impl.sceneColorWidth = impl.fbWidth;
    impl.sceneColorHeight = impl.fbHeight;
    impl.sceneColorFormat = kSceneColorFormat;
    return Result<void>::Ok();
}

auto EnsureSceneDepth(auto& impl) -> Result<void> {
    if (impl.fbWidth == 0 || impl.fbHeight == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SceneDepth: swapchain extent must be non-zero");
    }
    if (impl.sceneDepth.IsValid() && impl.sceneDepthWidth == impl.fbWidth &&
        impl.sceneDepthHeight == impl.fbHeight) {
        return Result<void>::Ok();
    }

    if (impl.sceneDepth.IsValid()) {
        impl.device->WaitIdle();
        DestroySceneDepth(impl);
    }

    rhi::TextureDesc desc;
    desc.width = impl.fbWidth;
    desc.height = impl.fbHeight;
    desc.format = impl.sceneDepthFormat;
    desc.dimension = rhi::TextureDimension::Texture2D;
    desc.usage = rhi::TextureUsage::DepthStencilAttachment;
    desc.debugName = "forward_scene_depth";

    auto textureResult = impl.gpuRuntime->CreateTexture(desc);
    if (textureResult.IsErr()) {
        return Result<void>::Err(textureResult.GetError(),
                                 "SceneDepth: " + std::string(textureResult.GetMessage()));
    }
    impl.sceneDepth = textureResult.Unwrap();
    impl.sceneDepthWidth = impl.fbWidth;
    impl.sceneDepthHeight = impl.fbHeight;
    return Result<void>::Ok();
}

void DestroyViewportColor(auto& impl) noexcept {
    if (impl.gpuRuntime != nullptr && impl.viewportColor.IsValid()) {
        RetireTextureOrFatal(impl, impl.viewportColor, "forward_viewport_color_destroy");
        impl.viewportColor.Reset();
    }
    impl.viewportColorWidth = 0;
    impl.viewportColorHeight = 0;
}

auto EnsureViewportColor(auto& impl) -> Result<void> {
    if (impl.fbWidth == 0 || impl.fbHeight == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ViewportColor: swapchain extent must be non-zero");
    }
    if (impl.viewportColor.IsValid() && impl.viewportColorWidth == impl.fbWidth &&
        impl.viewportColorHeight == impl.fbHeight) {
        return Result<void>::Ok();
    }
    if (impl.viewportColor.IsValid()) {
        impl.device->WaitIdle();
        DestroyViewportColor(impl);
    }
    rhi::TextureDesc desc;
    desc.width = impl.fbWidth;
    desc.height = impl.fbHeight;
    desc.format = kViewportColorFormat;
    desc.dimension = rhi::TextureDimension::Texture2D;
    desc.usage = rhi::TextureUsage::ColorAttachment | rhi::TextureUsage::Sampled;
    desc.debugName = "forward_viewport_color";
    auto textureResult = impl.gpuRuntime->CreateTexture(desc);
    if (textureResult.IsErr()) {
        return Result<void>::Err(textureResult.GetError(),
                                 "ViewportColor: " + std::string(textureResult.GetMessage()));
    }
    impl.viewportColor = textureResult.Unwrap();
    impl.viewportColorWidth = impl.fbWidth;
    impl.viewportColorHeight = impl.fbHeight;
    return Result<void>::Ok();
}

auto RecreateTonemapResources(auto& impl) -> Result<void> {
    const rhi::Format targetFormat = impl.output == ForwardViewportOutput::ViewportTexture
                                         ? kViewportColorFormat
                                         : impl.fbFormat;
    if (impl.tonemapResources.outputFormat == targetFormat &&
        impl.tonemapResources.pipeline.IsValid()) {
        return Result<void>::Ok();
    }
    if (impl.tonemapResources.pipeline.IsValid()) {
        impl.device->WaitIdle();
    }
    auto destroyResult =
        RetireTonemapResourcesAfterAlreadyCompletedWork(impl, "forward_tonemap_recreate");
    if (destroyResult.IsErr()) {
        return Result<void>::Err(destroyResult.GetError(),
                                 "Tonemap resource destroy: " +
                                     std::string(destroyResult.GetMessage()));
    }

    postprocess::TonemapPassCreateDesc desc;
    desc.vertexShaderSpirv = impl.tonemapVertSpirv;
    desc.fragmentShaderSpirv = impl.tonemapFragSpirv;
    desc.outputFormat = targetFormat;
    auto resources = postprocess::CreateTonemapPassResources(*impl.gpuRuntime, desc);
    if (resources.IsErr()) {
        return Result<void>::Err(resources.GetError(),
                                 "Tonemap resources: " + std::string(resources.GetMessage()));
    }
    impl.tonemapResources = resources.Unwrap();
    return Result<void>::Ok();
}

auto BindTonemapInput(auto& impl) -> Result<void> {
    auto bindResult =
        postprocess::BindTonemapPassInput(*impl.gpuRuntime, impl.tonemapResources, impl.sceneColor);
    if (bindResult.IsErr()) {
        return Result<void>::Err(bindResult.GetError(),
                                 "Tonemap input: " + std::string(bindResult.GetMessage()));
    }
    return Result<void>::Ok();
}

auto ValidateTraditionalGeometryContext(const ForwardSceneRuntimeContext& context,
                                        ForwardCameraSource cameraSource) -> Result<void> {
    if (!context.window) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardSceneRuntimeContext is missing Window");
    }
    if (context.rhiDevice == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardSceneRuntimeContext is missing RHIDevice");
    }
    if (context.gpuRuntime == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardSceneRuntimeContext is missing GpuRuntime");
    }
    if (!context.vfs || !context.assetRegistry || !context.resourceRegistry) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardSceneRuntimeContext is missing resource services");
    }
    if (!context.world || !context.sceneWorld || !context.computeWorldTransforms) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardSceneRuntimeContext is missing scene services");
    }
    if (cameraSource == ForwardCameraSource::EcsWorldCamera && !context.cameraSystem) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardSceneRuntimeContext is missing CameraSystem");
    }
    if (!context.jobSystem) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardSceneRuntimeContext is missing JobSystem");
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
            contextResult.GetError(), std::string(contextResult.GetMessage()));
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
    impl->output = options.output;
    impl->cameraSource = options.cameraSource;
    impl->environmentPolicy = options.environmentPolicy;

    auto fail =
        [&path, &impl](ErrorCode error,
                       std::string message) -> Result<std::unique_ptr<TraditionalGeometryBackend>> {
        path->impl_ = std::move(impl);
        path->DestroyImpl();
        return Result<std::unique_ptr<TraditionalGeometryBackend>>::Err(error, std::move(message));
    };

    auto& device = *impl->device;

    // Forward traditional geometry backend always renders with depth, so it requires a negotiated
    // format.
    impl->sceneDepthFormat = device.GetPreferredDepthFormat();
    if (impl->sceneDepthFormat == rhi::Format::Undefined) {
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
        return fail(sceneVertPackage.GetError(), std::string(sceneVertPackage.GetMessage()));
    }
    auto sceneFragPackage =
        library.FindVariantStage(sceneKey, shader::ShaderStage::Fragment, backend);
    if (sceneFragPackage.IsErr()) {
        return fail(sceneFragPackage.GetError(), std::string(sceneFragPackage.GetMessage()));
    }
    auto skyboxVertPackage =
        library.FindVariantStage(skyboxKey, shader::ShaderStage::Vertex, backend);
    if (skyboxVertPackage.IsErr()) {
        return fail(skyboxVertPackage.GetError(), std::string(skyboxVertPackage.GetMessage()));
    }
    auto skyboxFragPackage =
        library.FindVariantStage(skyboxKey, shader::ShaderStage::Fragment, backend);
    if (skyboxFragPackage.IsErr()) {
        return fail(skyboxFragPackage.GetError(), std::string(skyboxFragPackage.GetMessage()));
    }
    auto tonemapVertPackage =
        library.FindVariantStage(tonemapKey, shader::ShaderStage::Vertex, backend);
    if (tonemapVertPackage.IsErr()) {
        return fail(tonemapVertPackage.GetError(), std::string(tonemapVertPackage.GetMessage()));
    }
    auto tonemapFragPackage =
        library.FindVariantStage(tonemapKey, shader::ShaderStage::Fragment, backend);
    if (tonemapFragPackage.IsErr()) {
        return fail(tonemapFragPackage.GetError(), std::string(tonemapFragPackage.GetMessage()));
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
        return fail(vertResult.GetError(), std::string(vertResult.GetMessage()));
    }
    impl->vertShader = vertResult.Unwrap();

    auto fragResult = LoadShaderModule(device, sceneFragPackage.Unwrap(), "scene_frag");
    if (fragResult.IsErr()) {
        return fail(fragResult.GetError(), std::string(fragResult.GetMessage()));
    }
    impl->fragShader = fragResult.Unwrap();

    auto skyboxVertResult = LoadShaderModule(device, skyboxVertPackage.Unwrap(), "skybox_vert");
    if (skyboxVertResult.IsErr()) {
        return fail(skyboxVertResult.GetError(), std::string(skyboxVertResult.GetMessage()));
    }
    impl->skyboxVertShader = skyboxVertResult.Unwrap();

    auto skyboxFragResult = LoadShaderModule(device, skyboxFragPackage.Unwrap(), "skybox_frag");
    if (skyboxFragResult.IsErr()) {
        return fail(skyboxFragResult.GetError(), std::string(skyboxFragResult.GetMessage()));
    }
    impl->skyboxFragShader = skyboxFragResult.Unwrap();

    impl->tonemapVertSpirv = tonemapVertPackage.Unwrap().bytecode.bytes;
    impl->tonemapFragSpirv = tonemapFragPackage.Unwrap().bytecode.bytes;

    {
        auto groupResult = FindLayoutGroup(sceneLayout, "Frame");
        if (groupResult.IsErr()) {
            return fail(groupResult.GetError(), std::string(groupResult.GetMessage()));
        }
        auto layoutResult = CreateBindGroupLayoutFromReflection(device, *groupResult.Unwrap(),
                                                                "scene_frame_layout");
        if (layoutResult.IsErr()) {
            return fail(layoutResult.GetError(), std::string(layoutResult.GetMessage()));
        }
        impl->frameBindGroupLayout = layoutResult.Unwrap();
    }

    {
        auto groupResult = FindLayoutGroup(sceneLayout, "Material");
        if (groupResult.IsErr()) {
            return fail(groupResult.GetError(), std::string(groupResult.GetMessage()));
        }
        auto layoutResult = CreateBindGroupLayoutFromReflection(device, *groupResult.Unwrap(),
                                                                "scene_material_layout");
        if (layoutResult.IsErr()) {
            return fail(layoutResult.GetError(), std::string(layoutResult.GetMessage()));
        }
        impl->materialBindGroupLayout = layoutResult.Unwrap();
    }

    {
        auto groupResult = FindLayoutGroup(sceneLayout, "Environment");
        if (groupResult.IsErr()) {
            return fail(groupResult.GetError(), std::string(groupResult.GetMessage()));
        }
        auto layoutResult = CreateBindGroupLayoutFromReflection(device, *groupResult.Unwrap(),
                                                                "scene_environment_layout");
        if (layoutResult.IsErr()) {
            return fail(layoutResult.GetError(), std::string(layoutResult.GetMessage()));
        }
        impl->environmentBindGroupLayout = layoutResult.Unwrap();
    }

    rhi::BufferDesc uboDesc;
    uboDesc.size = sizeof(scene_renderer::SceneFrameUniforms);
    uboDesc.usage = rhi::BufferUsage::Uniform;
    uboDesc.memoryUsage = rhi::MemoryUsage::CpuToGpu;
    uboDesc.debugName = "scene_renderer_frame_ubo";
    auto uboResult = impl->gpuRuntime->CreateBuffer(uboDesc);
    if (uboResult.IsErr()) {
        return fail(uboResult.GetError(), std::string(uboResult.GetMessage()));
    }
    impl->frameUBO = uboResult.Unwrap();

    auto bindGroupResult = impl->gpuRuntime->AllocateBindGroup(gpu_runtime::RuntimeBindGroupDesc{
        .layout = impl->frameBindGroupLayout,
        .scope = gpu_runtime::DescriptorScope::Global,
        .kind = gpu_runtime::DescriptorKind::UniformBuffer,
        .debugName = "scene_renderer_frame_bind_group",
    });
    if (bindGroupResult.IsErr()) {
        return fail(bindGroupResult.GetError(), std::string(bindGroupResult.GetMessage()));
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
                    .range = sizeof(scene_renderer::SceneFrameUniforms),
                },
        },
    }};
    auto updateResult = impl->gpuRuntime->UpdateBindGroup(writes);
    if (updateResult.IsErr()) {
        return fail(updateResult.GetError(), std::string(updateResult.GetMessage()));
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
        return fail(layoutResult.GetError(), std::string(layoutResult.GetMessage()));
    }
    impl->pipelineLayout = layoutResult.Unwrap();

    auto swapchainResult = device.GetSwapchain();
    if (swapchainResult.IsErr()) {
        return fail(swapchainResult.GetError(), std::string(swapchainResult.GetMessage()));
    }
    const auto& swapchain = swapchainResult.Unwrap().get();
    impl->fbWidth = swapchain.GetWidth();
    impl->fbHeight = swapchain.GetHeight();
    impl->fbFormat = swapchain.GetFormat();

    auto sceneColorResult = EnsureSceneColor(*impl);
    if (sceneColorResult.IsErr()) {
        return fail(sceneColorResult.GetError(), std::string(sceneColorResult.GetMessage()));
    }

    auto sceneDepthResult = EnsureSceneDepth(*impl);
    if (sceneDepthResult.IsErr()) {
        return fail(sceneDepthResult.GetError(), std::string(sceneDepthResult.GetMessage()));
    }

    if (impl->output == ForwardViewportOutput::ViewportTexture) {
        auto viewportColorResult = EnsureViewportColor(*impl);
        if (viewportColorResult.IsErr()) {
            return fail(viewportColorResult.GetError(),
                        std::string(viewportColorResult.GetMessage()));
        }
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
    pipelineDesc.colorAttachmentFormat = kSceneColorFormat;
    pipelineDesc.topology = rhi::PrimitiveTopology::TriangleList;
    pipelineDesc.vertexBuffers = std::span<const rhi::VertexBufferLayoutDesc>(&vbLayout, 1);
    pipelineDesc.depthStencil.depthTestEnable = true;
    pipelineDesc.depthStencil.depthWriteEnable = true;
    pipelineDesc.depthStencil.depthCompareOp = rhi::CompareOp::Less;
    pipelineDesc.depthStencil.depthAttachmentFormat = impl->sceneDepthFormat;
    pipelineDesc.debugName = "scene_renderer_pipeline";

    auto pipelineResult = device.CreateGraphicsPipeline(pipelineDesc);
    if (pipelineResult.IsErr()) {
        return fail(pipelineResult.GetError(), std::string(pipelineResult.GetMessage()));
    }
    impl->pipeline = pipelineResult.Unwrap();

    rhi::GraphicsPipelineDesc skyboxDesc;
    skyboxDesc.vertexShader = impl->skyboxVertShader;
    skyboxDesc.fragmentShader = impl->skyboxFragShader;
    skyboxDesc.pipelineLayout = impl->pipelineLayout;
    skyboxDesc.colorAttachmentFormat = kSceneColorFormat;
    skyboxDesc.topology = rhi::PrimitiveTopology::TriangleList;
    skyboxDesc.depthStencil.depthAttachmentFormat = impl->sceneDepthFormat;
    skyboxDesc.debugName = "scene_skybox_pipeline";

    auto skyboxPipelineResult = device.CreateGraphicsPipeline(skyboxDesc);
    if (skyboxPipelineResult.IsErr()) {
        return fail(skyboxPipelineResult.GetError(),
                    std::string(skyboxPipelineResult.GetMessage()));
    }
    impl->skyboxPipeline = skyboxPipelineResult.Unwrap();

    auto tonemapResources = RecreateTonemapResources(*impl);
    if (tonemapResources.IsErr()) {
        return fail(tonemapResources.GetError(), std::string(tonemapResources.GetMessage()));
    }
    auto tonemapInput = BindTonemapInput(*impl);
    if (tonemapInput.IsErr()) {
        return fail(tonemapInput.GetError(), std::string(tonemapInput.GetMessage()));
    }

    impl->residency = std::make_unique<render_residency::RenderResidencyManager>(
        device, *impl->gpuRuntime, impl->materialBindGroupLayout,
        impl->environmentBindGroupLayout);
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
            return fail(depResult.GetError(),
                        "Forward traditional geometry backend scheduler dependency failed: " +
                            std::string(depResult.GetMessage()));
        }
    }
    if (auto depResult = impl->scheduler->AddDependency(renderCameraId, renderLightingId);
        depResult.IsErr()) {
        return fail(depResult.GetError(),
                    "Forward traditional geometry backend scheduler dependency failed: " +
                        std::string(depResult.GetMessage()));
    }
    if (auto depResult = impl->scheduler->AddDependency(renderCameraId, renderEnvironmentId);
        depResult.IsErr()) {
        return fail(depResult.GetError(),
                    "Forward traditional geometry backend scheduler dependency failed: " +
                        std::string(depResult.GetMessage()));
    }
    if (auto buildResult = impl->scheduler->Build(); buildResult.IsErr()) {
        return fail(buildResult.GetError(),
                    "Forward traditional geometry backend scheduler build failed: " +
                        std::string(buildResult.GetMessage()));
    }

    if (options.bootstrapSampleScene) {
        auto bootstrapResult = RegisterForwardTraditionalGeometryScene(*impl);
        if (bootstrapResult.IsErr()) {
            return fail(bootstrapResult.GetError(), std::string(bootstrapResult.GetMessage()));
        }
    }

    log::Write(log::Level::Info, kLogCategory,
               "Forward traditional geometry backend render path created (%ux%u)", impl->fbWidth,
               impl->fbHeight);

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

    RetireTonemapResourcesOrFatal(*impl_, "forward_tonemap_destroy");
    DestroySceneColor(*impl_);
    DestroySceneDepth(*impl_);
    DestroyViewportColor(*impl_);

    device->DestroyGraphicsPipeline(impl_->skyboxPipeline);
    impl_->skyboxPipeline.Reset();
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

    auto contextResult = ValidateTraditionalGeometryContext(engine, impl_->cameraSource);
    if (contextResult.IsErr()) {
        return contextResult;
    }

    auto swapchainResult = engine.rhiDevice->GetSwapchain();
    if (swapchainResult.IsOk()) {
        const auto& swapchain = swapchainResult.Unwrap().get();
        impl_->fbWidth = swapchain.GetWidth();
        impl_->fbHeight = swapchain.GetHeight();
        impl_->fbFormat = swapchain.GetFormat();
    } else {
        return Result<void>::Err(swapchainResult.GetError(),
                                 "Forward traditional geometry backend swapchain query failed: " +
                                     std::string(swapchainResult.GetMessage()));
    }

    // Editor override: drive the offscreen targets from the viewport panel size
    // instead of the swapchain extent. fbFormat still comes from the swapchain;
    // only the offscreen resolution changes. The swapchain pass reads the
    // swapchain's own extent, so it is unaffected.
    if (impl_->hasRequestedSize) {
        impl_->fbWidth = impl_->requestedWidth;
        impl_->fbHeight = impl_->requestedHeight;
    }

    auto sceneColorResult = EnsureSceneColor(*impl_);
    if (sceneColorResult.IsErr()) {
        return sceneColorResult;
    }
    auto sceneDepthResult = EnsureSceneDepth(*impl_);
    if (sceneDepthResult.IsErr()) {
        return sceneDepthResult;
    }
    if (impl_->output == ForwardViewportOutput::ViewportTexture) {
        auto viewportColorResult = EnsureViewportColor(*impl_);
        if (viewportColorResult.IsErr()) {
            return viewportColorResult;
        }
    }
    auto tonemapResult = RecreateTonemapResources(*impl_);
    if (tonemapResult.IsErr()) {
        return tonemapResult;
    }
    auto tonemapInput = BindTonemapInput(*impl_);
    if (tonemapInput.IsErr()) {
        return tonemapInput;
    }

    float aspectRatio = 0.0F;
    if (impl_->cameraSource == ForwardCameraSource::EcsWorldCamera) {
        aspectRatio = 16.0F / 9.0F;
    }
    if (impl_->fbWidth > 0 && impl_->fbHeight > 0) {
        aspectRatio = static_cast<float>(impl_->fbWidth) / static_cast<float>(impl_->fbHeight);
    }
    impl_->world->SetSingleton<scene::SceneViewport>(scene::SceneViewport{aspectRatio});

    if (impl_->cameraSource == ForwardCameraSource::ExternalSceneCameraView) {
        if (impl_->pendingExternalCameraView.has_value()) {
            impl_->world->SetSingleton<scene::SceneCameraView>(*impl_->pendingExternalCameraView);
            impl_->pendingExternalCameraView.reset();
        } else {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ExternalSceneCameraView mode requires SetExternalCameraView before Extract");
        }
    }

    // Run the sequential scheduler now that SceneViewport is set. It flushes world
    // transforms (PostUpdate) and runs the render-side extraction systems
    // in a deterministic order. In external camera mode, RenderCameraSystem reads
    // the SceneCameraView written above rather than a CameraSystem output.
    // cullingSystem and sceneRenderer follow as direct render-internal calls.
    if (auto execResult = impl_->scheduler->Execute(); execResult.IsErr()) {
        return Result<void>::Err(execResult.GetError(),
                                 "Forward traditional geometry backend scheduler execute failed: " +
                                     std::string(execResult.GetMessage()));
    }

    auto cullResult = impl_->cullingSystem->Run();
    if (cullResult.IsErr()) {
        return Result<void>::Err(cullResult.GetError(), std::string(cullResult.GetMessage()));
    }

    auto renderResult = impl_->sceneRenderer->OnUpdate();
    if (renderResult.IsErr()) {
        return Result<void>::Err(renderResult.GetError(), std::string(renderResult.GetMessage()));
    }
    auto drawCommandResult = BuildForwardDrawCommandsFromRenderItems(*impl_);
    if (drawCommandResult.IsErr()) {
        return Result<void>::Err(
            drawCommandResult.GetError(),
            "Forward traditional geometry backend RenderItem draw build failed: " +
                std::string(drawCommandResult.GetMessage()));
    }

    auto environmentResult = ResolveEnvironmentForFrame(*impl_);
    if (environmentResult.IsErr()) {
        return environmentResult;
    }

    auto viewDataResult = impl_->world->GetSingleton<scene_renderer::RenderViewData>();
    if (viewDataResult.IsErr()) {
        return Result<void>::Err(viewDataResult.GetError(),
                                 "Forward traditional geometry backend missing RenderViewData");
    }

    auto lightingDataResult = impl_->world->GetSingleton<scene_renderer::RenderLightingData>();
    if (lightingDataResult.IsErr()) {
        return Result<void>::Err(lightingDataResult.GetError(),
                                 "Forward traditional geometry backend missing RenderLightingData");
    }

    auto frameUniformsResult = scene_renderer::BuildSceneFrameUniforms(
        viewDataResult.Unwrap().get(), lightingDataResult.Unwrap().get(),
        impl_->currentFrameHasEnvironment);
    if (frameUniformsResult.IsErr()) {
        return Result<void>::Err(frameUniformsResult.GetError(),
                                 std::string(frameUniformsResult.GetMessage()));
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
        return Result<void>::Err(uploadResult.GetError(), std::string(uploadResult.GetMessage()));
    }
    auto consumeResult = impl_->gpuRuntime->ConsumeUpload(uploadResult.Unwrap());
    if (consumeResult.IsErr()) {
        return Result<void>::Err(consumeResult.GetError(),
                                 std::string(consumeResult.GetMessage()));
    }
    return Result<void>::Ok();
}

auto TraditionalGeometryBackend::BuildFrameGraph(ForwardFrameGraphContext& context)
    -> Result<void> {
    auto& builder = context.frameGraph.GetBuilder();
    const auto frameSerial =
        context.frameResource.has_value() ? context.frameResource->frameSerial : 0U;
    const auto frameSlot = context.frameResource.has_value() ? context.frameResource->frameSlot
                                                             : frame_graph::kInvalidFrameSlot;
    impl_->sceneColorResource = builder.ImportTexture(
        "SceneColor", impl_->sceneColor,
        frame_graph::FrameGraphTextureDesc{
            .width = impl_->sceneColorWidth,
            .height = impl_->sceneColorHeight,
            .format = kSceneColorFormat,
            .debugName = "SceneColor",
            .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
            .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent,
            .outputKind = frame_graph::FrameOutputKind::Offscreen,
            .outputPolicy = frame_graph::FrameOutputPolicy::SameFrame,
            .frameSerial = frameSerial,
            .frameSlot = frameSlot,
        });
    impl_->sceneDepthResource = builder.ImportTexture(
        "SceneDepth", impl_->sceneDepth,
        frame_graph::FrameGraphTextureDesc{
            .width = impl_->sceneDepthWidth,
            .height = impl_->sceneDepthHeight,
            .format = impl_->sceneDepthFormat,
            .debugName = "SceneDepth",
            .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
            .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent,
            .outputKind = frame_graph::FrameOutputKind::Offscreen,
            .outputPolicy = frame_graph::FrameOutputPolicy::SameFrame,
            .frameSerial = frameSerial,
            .frameSlot = frameSlot,
        });
    impl_->viewportColorResource = frame_graph::kInvalidResourceHandle;

    auto scenePassResult = builder.BeginPass(
        "scene_color", frame_graph::PassType::Graphics,
        [this](frame_graph::ExecuteContext& ctx) -> Result<void> {
            auto sceneColor = ctx.ResolveTexture(impl_->sceneColorResource,
                                                 frame_graph::FrameAccessIntent::Write);
            if (sceneColor.IsErr()) {
                return Result<void>::Err(
                    sceneColor.GetError(),
                    "Forward traditional geometry backend SceneColor resolve failed: " +
                        std::string(sceneColor.GetMessage()));
            }
            auto sceneDepth = ctx.ResolveTexture(impl_->sceneDepthResource,
                                                 frame_graph::FrameAccessIntent::Write);
            if (sceneDepth.IsErr()) {
                return Result<void>::Err(
                    sceneDepth.GetError(),
                    "Forward traditional geometry backend SceneDepth resolve failed: " +
                        std::string(sceneDepth.GetMessage()));
            }
            const auto renderWidth = impl_->sceneColorWidth;
            const auto renderHeight = impl_->sceneColorHeight;

            rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
            renderingInfo.colorAttachment.target.texture = sceneColor.Unwrap();
            renderingInfo.colorAttachment.format = kSceneColorFormat;
            renderingInfo.colorAttachment.clearColor = {0.05F, 0.08F, 0.12F, 1.0F};
            auto sceneColorFinalState = ctx.ResolveAttachmentFinalState(impl_->sceneColorResource);
            if (sceneColorFinalState.IsErr()) {
                return Result<void>::Err(
                    sceneColorFinalState.GetError(),
                    "Forward traditional geometry backend SceneColor final state resolve failed: " +
                        std::string(sceneColorFinalState.GetMessage()));
            }
            renderingInfo.colorAttachment.finalState = sceneColorFinalState.Unwrap();
            renderingInfo.renderWidth = renderWidth;
            renderingInfo.renderHeight = renderHeight;
            renderingInfo.hasDepth = true;
            renderingInfo.depthAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
            renderingInfo.depthAttachment.target.texture = sceneDepth.Unwrap();
            renderingInfo.depthAttachment.format = impl_->sceneDepthFormat;
            renderingInfo.depthAttachment.clearDepth = 1.0F;
            renderingInfo.depthAttachment.loadOp = rhi::LoadOp::Clear;
            renderingInfo.depthAttachment.storeOp = rhi::StoreOp::DontCare;
            auto sceneDepthFinalState = ctx.ResolveAttachmentFinalState(impl_->sceneDepthResource);
            if (sceneDepthFinalState.IsErr()) {
                return Result<void>::Err(
                    sceneDepthFinalState.GetError(),
                    "Forward traditional geometry backend SceneDepth final state resolve failed: " +
                        std::string(sceneDepthFinalState.GetMessage()));
            }
            renderingInfo.depthAttachment.finalState = sceneDepthFinalState.Unwrap();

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
                return failInPass(Result<void>::Err(
                    ErrorCode::InvalidData, "Forward traditional geometry backend environment bind "
                                            "group was not resolved before rendering"));
            }

            auto frameBind =
                ctx.commandList.SetBindGroup(0, impl_->pipelineLayout, impl_->frameBindGroup);
            if (frameBind.IsErr())
                return failInPass(frameBind);

            auto environmentBind = ctx.commandList.SetBindGroup(2, impl_->pipelineLayout,
                                                                impl_->currentEnvironmentBindGroup);
            if (environmentBind.IsErr())
                return failInPass(environmentBind);

            if (impl_->currentFrameHasEnvironment) {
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

            for (const auto& draw : impl_->frameDrawCommands) {
                auto vbSet = ctx.commandList.SetVertexBuffer(draw.vertexBuffer);
                if (vbSet.IsErr())
                    return failInPass(vbSet);

                auto ibSet = ctx.commandList.SetIndexBuffer(draw.indexBuffer);
                if (ibSet.IsErr())
                    return failInPass(ibSet);

                auto matBind =
                    ctx.commandList.SetBindGroup(1, impl_->pipelineLayout, draw.materialBindGroup);
                if (matBind.IsErr())
                    return failInPass(matBind);

                auto modelSpan = std::as_bytes(std::span{&draw.model, 1});
                auto pcResult = ctx.commandList.PushConstants(
                    impl_->pipelineLayout, rhi::ShaderStageMask::Vertex, 0, modelSpan);
                if (pcResult.IsErr())
                    return failInPass(pcResult);

                auto drawResult = ctx.commandList.DrawIndexed(draw.indexCount, 1, draw.firstIndex,
                                                              draw.vertexOffset);
                if (drawResult.IsErr())
                    return failInPass(drawResult);
            }

            return ctx.commandList.EndRendering();
        });
    if (scenePassResult.IsErr()) {
        return scenePassResult;
    }
    auto sceneColorAttachment = builder.SetColorAttachment(impl_->sceneColorResource,
                                                           rhi::LoadOp::Clear, rhi::StoreOp::Store);
    if (sceneColorAttachment.IsErr()) {
        return sceneColorAttachment;
    }
    auto sceneDepthAttachment = builder.SetDepthAttachment(
        impl_->sceneDepthResource, rhi::LoadOp::Clear, rhi::StoreOp::DontCare);
    if (sceneDepthAttachment.IsErr()) {
        return sceneDepthAttachment;
    }

    postprocess::TonemapPassDesc tonemapDesc;
    tonemapDesc.hdrInput = postprocess::PostProcessImage{
        .texture = impl_->sceneColor,
        .resource = impl_->sceneColorResource,
        .width = impl_->sceneColorWidth,
        .height = impl_->sceneColorHeight,
        .format = kSceneColorFormat,
    };
    if (impl_->output == ForwardViewportOutput::ViewportTexture) {
        impl_->viewportColorResource = builder.ImportTexture(
            "ViewportColor", impl_->viewportColor,
            frame_graph::FrameGraphTextureDesc{
                .width = impl_->viewportColorWidth,
                .height = impl_->viewportColorHeight,
                .format = kViewportColorFormat,
                .debugName = "ViewportColor",
                .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
                .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent,
                .outputKind = frame_graph::FrameOutputKind::Viewport,
                .outputPolicy = frame_graph::FrameOutputPolicy::SameFrame,
                .frameSerial = frameSerial,
                .frameSlot = frameSlot,
            });
        tonemapDesc.ldrOutput = postprocess::PostProcessImage{
            .texture = impl_->viewportColor,
            .resource = impl_->viewportColorResource,
            .width = impl_->viewportColorWidth,
            .height = impl_->viewportColorHeight,
            .format = kViewportColorFormat,
        };
    } else {
        tonemapDesc.ldrOutput = postprocess::PostProcessImage{
            .resource = builder.ImportBackbuffer(
                "swapchain",
                frame_graph::FrameGraphTextureDesc{
                    .width = impl_->fbWidth,
                    .height = impl_->fbHeight,
                    .format = impl_->fbFormat,
                    .debugName = "swapchain",
                    .importedOwnership = frame_graph::ImportedResourceOwnership::Swapchain,
                    .lifetime = frame_graph::FrameResourceLifetime::ImportedCurrentFrame,
                    .outputKind = frame_graph::FrameOutputKind::Swapchain,
                    .outputPolicy = frame_graph::FrameOutputPolicy::DirectPresent,
                    .frameSerial = frameSerial,
                    .frameSlot = frameSlot,
                }),
            .width = impl_->fbWidth,
            .height = impl_->fbHeight,
            .format = impl_->fbFormat,
        };
    }
    tonemapDesc.exposure = 1.0F;
    auto tonemapResult =
        postprocess::AddTonemapPass(context.frameGraph, impl_->tonemapResources, tonemapDesc);
    if (tonemapResult.IsErr()) {
        return Result<void>::Err(tonemapResult.GetError(), std::string(tonemapResult.GetMessage()));
    }
    return Result<void>::Ok();
}

void TraditionalGeometryBackend::OnFramebufferResized(ForwardSceneRuntimeContext&,
                                                      std::uint32_t width, std::uint32_t height) {
    impl_->fbWidth = width;
    impl_->fbHeight = height;
}

void TraditionalGeometryBackend::Shutdown(ForwardSceneRuntimeContext&) {
    DestroyImpl();
}

auto TraditionalGeometryBackend::GetViewportColor() const noexcept -> rhi::TextureHandle {
    return impl_ ? impl_->viewportColor : rhi::TextureHandle{};
}

auto TraditionalGeometryBackend::GetViewportColorWidth() const noexcept -> std::uint32_t {
    return impl_ ? impl_->viewportColorWidth : 0;
}

auto TraditionalGeometryBackend::GetViewportColorHeight() const noexcept -> std::uint32_t {
    return impl_ ? impl_->viewportColorHeight : 0;
}

auto TraditionalGeometryBackend::GetViewportColorFormat() const noexcept -> rhi::Format {
    return kViewportColorFormat;
}

auto TraditionalGeometryBackend::GetViewportColorFrameGraphResource() const noexcept
    -> frame_graph::ResourceHandle {
    return impl_ ? impl_->viewportColorResource : frame_graph::kInvalidResourceHandle;
}

auto TraditionalGeometryBackend::GetFrameDiagnostics() const noexcept
    -> const ForwardPipelineFrameDiagnostics& {
    static const ForwardPipelineFrameDiagnostics kEmptyDiagnostics{};
    return impl_ ? impl_->frameDiagnostics : kEmptyDiagnostics;
}

auto TraditionalGeometryBackend::SetViewportRenderSize(std::uint32_t width, std::uint32_t height)
    -> Result<void> {
    if (width == 0 || height == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetViewportRenderSize: width and height must be non-zero");
    }
    impl_->hasRequestedSize = true;
    impl_->requestedWidth = width;
    impl_->requestedHeight = height;
    return Result<void>::Ok();
}

auto TraditionalGeometryBackend::SetExternalCameraView(const scene::SceneCameraView& view)
    -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetExternalCameraView: render path is not initialized");
    }
    if (impl_->cameraSource != ForwardCameraSource::ExternalSceneCameraView) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "SetExternalCameraView is only valid in ExternalSceneCameraView mode");
    }
    impl_->pendingExternalCameraView = view;
    return Result<void>::Ok();
}

void TraditionalGeometryBackend::ClearViewportRenderSize() noexcept {
    impl_->hasRequestedSize = false;
    impl_->requestedWidth = 0;
    impl_->requestedHeight = 0;
}

} // namespace duct::render_pipeline_forward
