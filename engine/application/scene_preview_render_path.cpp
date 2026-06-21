#include "scene_preview_render_path.h"

#include "engine/camera/camera_component.h"
#include "engine/camera/camera_system.h"
#include "engine/core/identity/artifact_id.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/io/vfs.h"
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
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/gpu_upload/mesh_upload.h"
#include "engine/rendering/postprocess/tonemap_pass.h"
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
#include "engine/rendering/scene_renderer/draw_command.h"
#include "engine/rendering/scene_renderer/gpu_environment_cache.h"
#include "engine/rendering/scene_renderer/gpu_material_cache.h"
#include "engine/rendering/scene_renderer/gpu_mesh_cache.h"
#include "engine/rendering/scene_renderer/gpu_texture_cache.h"
#include "engine/rendering/scene_renderer/loaded_mesh_resolver.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/render_camera_system.h"
#include "engine/rendering/scene_renderer/render_environment.h"
#include "engine/rendering/scene_renderer/render_environment_system.h"
#include "engine/rendering/scene_renderer/render_lighting.h"
#include "engine/rendering/scene_renderer/render_lighting_system.h"
#include "engine/rendering/scene_renderer/scene_frame_uniforms.h"
#include "engine/rendering/scene_renderer/scene_renderer.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/load_plan.h"
#include "engine/resource/resource_load_request.h"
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
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace duct::app {

static constexpr log::Category kLogCategory{"ScenePreviewRenderPath"};
static constexpr rhi::Format kSceneColorFormat = rhi::Format::R16G16B16A16_SFloat;
static constexpr rhi::Format kViewportColorFormat = rhi::Format::R8G8B8A8_UNorm;

static auto ReadFile(const std::string& path) -> Result<std::vector<std::byte>> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::FileNotFound,
                                                   "Failed to open: " + path);
    }
    auto size = file.tellg();
    if (size <= 0) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::FileCorrupted,
                                                   "Empty shader file: " + path);
    }
    file.seekg(0, std::ios::beg);
    std::vector<std::byte> buffer(static_cast<std::size_t>(size));
    if (!file.read(reinterpret_cast<char*>(buffer.data()), size)) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::FileCorrupted,
                                                   "Failed to read: " + path);
    }
    return Result<std::vector<std::byte>>::Ok(std::move(buffer));
}

static auto LoadShaderModule(rhi::RHIDevice& device, const std::string& shaderDir,
                             const char* filename, rhi::ShaderStage stage, const char* debugName)
    -> Result<rhi::ShaderHandle> {
    std::string path = shaderDir + "/scene_renderer/" + filename;
    auto spirv = ReadFile(path);
    if (spirv.IsErr()) {
        return Result<rhi::ShaderHandle>::Err(spirv.GetError(), std::string(spirv.GetMessage()));
    }
    auto spirvBytes = std::move(spirv).Unwrap();

    rhi::ShaderModuleDesc desc;
    desc.stage = stage;
    desc.bytecode = spirvBytes;
    desc.debugName = debugName;
    return device.CreateShaderModule(desc);
}

static auto ReadShaderBytes(const std::string& shaderDir, const char* subdir, const char* filename)
    -> Result<std::vector<std::byte>> {
    return ReadFile(shaderDir + "/" + subdir + "/" + filename);
}

struct ScenePreviewRenderPath::Impl {
    rhi::RHIDevice* device = nullptr;
    gpu::GPUResourceBridge* bridge = nullptr;
    io::VFS* vfs = nullptr;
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

    SceneViewportOutput output = SceneViewportOutput::Swapchain;
    ScenePreviewCameraSource cameraSource = ScenePreviewCameraSource::EcsWorldCamera;
    std::optional<scene::SceneCameraView> pendingExternalCameraView;
    bool externalCameraMissingLogged = false;
    rhi::TextureHandle viewportColor;
    frame_graph::ResourceHandle viewportColorResource = frame_graph::kInvalidResourceHandle;
    std::uint32_t viewportColorWidth = 0;
    std::uint32_t viewportColorHeight = 0;

    std::unique_ptr<scene_renderer::RenderCameraSystem> renderCameraSystem;
    std::unique_ptr<scene_renderer::CullingSystem> cullingSystem;
    std::unique_ptr<scene_renderer::SceneRenderer> sceneRenderer;
    std::unique_ptr<scene_renderer::GpuEnvironmentCache> environmentCache;
    std::unique_ptr<scene_renderer::GpuMaterialCache> materialCache;
    std::unique_ptr<scene_renderer::GpuMeshCache> meshCache;
    std::unique_ptr<scene_renderer::GpuTextureCache> textureCache;
    std::unique_ptr<scene_renderer::RenderEnvironmentSystem> renderEnvironmentSystem;
    std::unique_ptr<scene_renderer::RenderLightingSystem> renderLightingSystem;
    rhi::BindGroupHandle currentEnvironmentBindGroup;
    bool currentFrameHasEnvironment = false;

    ecs::EntityHandle previewMeshEntity = ecs::EntityHandle::Null();
    ecs::EntityHandle previewCameraEntity = ecs::EntityHandle::Null();
    ecs::EntityHandle previewLightEntity = ecs::EntityHandle::Null();
    ecs::EntityHandle previewEnvironmentEntity = ecs::EntityHandle::Null();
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
    bool sampleVfsMounted = false;
    std::filesystem::path sampleTempDir;
    core::AssetId sampleMeshAssetId;
    core::AssetId sampleTextureAssetId;
    core::AssetId sampleMaterialAssetId;
    core::AssetId sampleEnvironmentAssetId;
    resource::ResourceHandle<resource::MeshResource> sampleMeshHandle;
    resource::ResourceHandle<resource::TextureResource> sampleTextureHandle;
    resource::ResourceHandle<resource::MaterialResource> sampleMaterialHandle;
    resource::ResourceHandle<resource::EnvironmentResource> sampleEnvironmentHandle;
    resource::ResourceHandle<resource::TextureResource> brdfLutHandle;
};

auto MakeSampleTempDir() -> Result<std::filesystem::path> {
    auto dir = std::filesystem::temp_directory_path() /
               ("duct_scene_preview_sample_" + core::FormatGuid(core::GenerateAssetIdV4()));
    std::error_code ec;
    if (!std::filesystem::create_directories(dir, ec)) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath,
            "Failed to create scene preview sample temp directory: " + dir.string());
    }
    return Result<std::filesystem::path>::Ok(std::move(dir));
}

auto WriteBinaryFile(const std::filesystem::path& path, std::span<const std::byte> bytes)
    -> Result<void> {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "Failed to open sample resource path: " + path.string());
    }
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    if (!file.good()) {
        return Result<void>::Err(ErrorCode::Unknown,
                                 "Failed to write sample resource path: " + path.string());
    }
    return Result<void>::Ok();
}

auto WriteSampleResources(auto& impl, const resource::MeshResource& mesh,
                          const resource::TextureResource& texture,
                          const resource::MaterialResource& material) -> Result<void> {
    auto tempDirResult = MakeSampleTempDir();
    if (tempDirResult.IsErr()) {
        return Result<void>::Err(tempDirResult.GetError(), std::string(tempDirResult.GetMessage()));
    }
    impl.sampleTempDir = std::move(tempDirResult).Unwrap();

    auto meshBytesResult = resource::WriteMeshToBytes(mesh);
    if (meshBytesResult.IsErr()) {
        return Result<void>::Err(meshBytesResult.GetError(),
                                 std::string(meshBytesResult.GetMessage()));
    }
    auto meshBytes = std::move(meshBytesResult).Unwrap();
    auto writeMesh = WriteBinaryFile(impl.sampleTempDir / "scene_preview.ductmesh", meshBytes);
    if (writeMesh.IsErr()) {
        return writeMesh;
    }

    auto textureBytesResult = resource::WriteTextureToBytes(texture);
    if (textureBytesResult.IsErr()) {
        return Result<void>::Err(textureBytesResult.GetError(),
                                 std::string(textureBytesResult.GetMessage()));
    }
    auto textureBytes = std::move(textureBytesResult).Unwrap();
    auto writeTexture =
        WriteBinaryFile(impl.sampleTempDir / "scene_preview_0.ducttexture", textureBytes);
    if (writeTexture.IsErr()) {
        return writeTexture;
    }

    auto materialBytesResult = resource::WriteMaterialToBytes(material);
    if (materialBytesResult.IsErr()) {
        return Result<void>::Err(materialBytesResult.GetError(),
                                 std::string(materialBytesResult.GetMessage()));
    }
    auto materialBytes = std::move(materialBytesResult).Unwrap();
    auto writeMaterial =
        WriteBinaryFile(impl.sampleTempDir / "scene_preview_0.ductmaterial", materialBytes);
    if (writeMaterial.IsErr()) {
        return writeMaterial;
    }

    return Result<void>::Ok();
}

auto MakeSampleManifest(core::AssetId meshId, core::AssetId textureId, core::AssetId materialId)
    -> resource::AssetManifest {
    resource::AssetManifest manifest;
    manifest.manifestVersion = 3;
    manifest.rootMeshAssetId = meshId;
    manifest.assets.push_back(resource::ManifestEntry{
        .assetId = meshId,
        .artifactId = core::ArtifactId{0x1000000000000000ULL, 0x0000000000000001ULL},
        .typeName = std::string(resource::ResourceTraits<resource::MeshResource>::GetTypeName()),
        .path = "scene_preview.ductmesh",
        .kind = resource::ManifestAssetKind::Mesh,
        .slot = 0,
    });
    manifest.assets.push_back(resource::ManifestEntry{
        .assetId = textureId,
        .artifactId = core::ArtifactId{0x1000000000000000ULL, 0x0000000000000002ULL},
        .typeName = std::string(resource::ResourceTraits<resource::TextureResource>::GetTypeName()),
        .path = "scene_preview_0.ducttexture",
        .kind = resource::ManifestAssetKind::AlbedoTexture,
        .slot = 0,
    });
    manifest.assets.push_back(resource::ManifestEntry{
        .assetId = materialId,
        .artifactId = core::ArtifactId{0x1000000000000000ULL, 0x0000000000000003ULL},
        .typeName =
            std::string(resource::ResourceTraits<resource::MaterialResource>::GetTypeName()),
        .path = "scene_preview_0.ductmaterial",
        .kind = resource::ManifestAssetKind::Material,
        .slot = 0,
    });
    manifest.dependencies.push_back(resource::ManifestDependency{
        .fromAssetId = materialId,
        .toAssetId = textureId,
        .usage = resource::ManifestDependencyUsage::Albedo,
    });
    return manifest;
}

auto LoadSampleResources(auto& impl, const resource::LoadPlan& plan) -> Result<void> {
    for (const auto& batch : plan.batches) {
        for (const auto nodeIndex : batch.nodeIndices) {
            const auto& node = plan.nodes[nodeIndex];
            if (node.kind == resource::ManifestAssetKind::Mesh) {
                auto loadResult = resource::LoadResourceNow<resource::MeshResource>(
                    *impl.resourceRegistry, *impl.assetRegistry, node.request);
                if (loadResult.IsErr()) {
                    return Result<void>::Err(loadResult.GetError(),
                                             std::string(loadResult.GetMessage()));
                }
                impl.sampleMeshHandle = std::move(loadResult).Unwrap();
            } else if (node.kind == resource::ManifestAssetKind::AlbedoTexture) {
                auto loadResult = resource::LoadResourceNow<resource::TextureResource>(
                    *impl.resourceRegistry, *impl.assetRegistry, node.request);
                if (loadResult.IsErr()) {
                    return Result<void>::Err(loadResult.GetError(),
                                             std::string(loadResult.GetMessage()));
                }
                impl.sampleTextureHandle = std::move(loadResult).Unwrap();
            } else if (node.kind == resource::ManifestAssetKind::Material) {
                auto loadResult = resource::LoadResourceNow<resource::MaterialResource>(
                    *impl.resourceRegistry, *impl.assetRegistry, node.request);
                if (loadResult.IsErr()) {
                    return Result<void>::Err(loadResult.GetError(),
                                             std::string(loadResult.GetMessage()));
                }
                impl.sampleMaterialHandle = std::move(loadResult).Unwrap();
            } else if (node.kind == resource::ManifestAssetKind::EnvironmentMap) {
                auto loadResult = resource::LoadResourceNow<resource::EnvironmentResource>(
                    *impl.resourceRegistry, *impl.assetRegistry, node.request);
                if (loadResult.IsErr()) {
                    return Result<void>::Err(loadResult.GetError(),
                                             std::string(loadResult.GetMessage()));
                }
                impl.sampleEnvironmentHandle = std::move(loadResult).Unwrap();
            }
        }
    }
    return Result<void>::Ok();
}

auto EnsureBrdfLutLoaded(auto& impl)
    -> Result<resource::ResourceHandle<resource::TextureResource>> {
    if (!impl.brdfLutHandle.IsNull() &&
        impl.resourceRegistry->IsValid<resource::TextureResource>(impl.brdfLutHandle)) {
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

    auto loadResult = impl.resourceRegistry->Load<resource::TextureResource>(pathResult.Unwrap());
    if (loadResult.IsErr()) {
        return Result<resource::ResourceHandle<resource::TextureResource>>::Err(
            loadResult.GetError(),
            "BRDF LUT resource load failed: " + std::string(loadResult.GetMessage()));
    }
    impl.brdfLutHandle = loadResult.Unwrap();
    return Result<resource::ResourceHandle<resource::TextureResource>>::Ok(impl.brdfLutHandle);
}

auto EnsureDefaultEnvironmentLoaded(auto& impl)
    -> Result<resource::ResourceHandle<resource::EnvironmentResource>> {
    if (!impl.sampleEnvironmentHandle.IsNull() &&
        impl.resourceRegistry->IsValid<resource::EnvironmentResource>(
            impl.sampleEnvironmentHandle)) {
        return Result<resource::ResourceHandle<resource::EnvironmentResource>>::Ok(
            impl.sampleEnvironmentHandle);
    }

    auto typeResult =
        impl.assetRegistry->GetRegisteredTypeHash(scene_renderer::kDefaultEnvironmentAssetId);
    if (typeResult.IsErr()) {
        return Result<resource::ResourceHandle<resource::EnvironmentResource>>::Err(
            typeResult.GetError(),
            "Default environment asset is not registered: " + std::string(typeResult.GetMessage()));
    }
    if (typeResult.Unwrap() !=
        resource::ResourceTraits<resource::EnvironmentResource>::GetTypeHash()) {
        return Result<resource::ResourceHandle<resource::EnvironmentResource>>::Err(
            ErrorCode::ResourceTypeMismatch,
            "Default environment asset is registered with the wrong type");
    }

    auto pathResult = impl.assetRegistry->GetPath(scene_renderer::kDefaultEnvironmentAssetId);
    if (pathResult.IsErr()) {
        return Result<resource::ResourceHandle<resource::EnvironmentResource>>::Err(
            pathResult.GetError(), "Default environment asset path lookup failed: " +
                                       std::string(pathResult.GetMessage()));
    }

    auto loadResult =
        impl.resourceRegistry->Load<resource::EnvironmentResource>(pathResult.Unwrap());
    if (loadResult.IsErr()) {
        return Result<resource::ResourceHandle<resource::EnvironmentResource>>::Err(
            loadResult.GetError(),
            "Default environment resource load failed: " + std::string(loadResult.GetMessage()));
    }
    impl.sampleEnvironmentHandle = loadResult.Unwrap();
    return Result<resource::ResourceHandle<resource::EnvironmentResource>>::Ok(
        impl.sampleEnvironmentHandle);
}

auto ResolveEnvironmentForFrame(auto& impl) -> Result<void> {
    auto environmentDataResult = impl.world->GetSingleton<scene_renderer::RenderEnvironmentData>();
    if (environmentDataResult.IsErr()) {
        return Result<void>::Err(environmentDataResult.GetError(),
                                 "Scene preview missing RenderEnvironmentData");
    }
    const auto& environmentData = environmentDataResult.Unwrap().get();
    impl.currentFrameHasEnvironment = false;

    if (!environmentData.hasEnvironment) {
        if (environmentData.status ==
            scene_renderer::RenderEnvironmentStatus::MultipleActiveEnvironments) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Scene preview has multiple active EnvironmentComponent instances");
        }
        if (environmentData.status == scene_renderer::RenderEnvironmentStatus::NullEnvironmentRef) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Scene preview has an active EnvironmentComponent with a null "
                                     "environment reference");
        }
        if (environmentData.status != scene_renderer::RenderEnvironmentStatus::NoEnvironment) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Scene preview environment state is inconsistent with the environment status");
        }

        auto inertResult = impl.environmentCache->GetInertEntry();
        if (inertResult.IsErr()) {
            return Result<void>::Err(inertResult.GetError(),
                                     "Scene preview inert environment failed: " +
                                         std::string(inertResult.GetMessage()));
        }
        impl.currentEnvironmentBindGroup = inertResult.Unwrap().get().bindGroup;
        return Result<void>::Ok();
    }

    auto environmentHandleResult =
        scene_renderer::FindLoadedResourceRef<resource::EnvironmentResource>(
            environmentData.environment, *impl.assetRegistry, *impl.resourceRegistry);
    if (environmentHandleResult.IsErr()) {
        return Result<void>::Err(environmentHandleResult.GetError(),
                                 "Scene preview environment resolve failed: " +
                                     std::string(environmentHandleResult.GetMessage()));
    }
    auto environmentHandle = environmentHandleResult.Unwrap();

    auto environmentResult = impl.resourceRegistry->Get(environmentHandle);
    if (environmentResult.IsErr()) {
        return Result<void>::Err(environmentResult.GetError(),
                                 "Scene preview environment resource lookup failed: " +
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
                                 "Scene preview BRDF LUT lookup failed: " +
                                     std::string(brdfResourceResult.GetMessage()));
    }

    auto brdfTextureResult =
        impl.textureCache->GetOrUpload(brdfHandleResult.Unwrap(), brdfResourceResult.Unwrap());
    if (brdfTextureResult.IsErr()) {
        return Result<void>::Err(brdfTextureResult.GetError(),
                                 "Scene preview BRDF LUT GPU upload failed: " +
                                     std::string(brdfTextureResult.GetMessage()));
    }

    auto environmentEntryResult = impl.environmentCache->GetOrUpload(
        environmentHandle, environmentResult.Unwrap(), brdfTextureResult.Unwrap());
    if (environmentEntryResult.IsErr()) {
        return Result<void>::Err(environmentEntryResult.GetError(),
                                 "Scene preview environment GPU upload failed: " +
                                     std::string(environmentEntryResult.GetMessage()));
    }
    impl.currentEnvironmentBindGroup = environmentEntryResult.Unwrap().get().bindGroup;
    impl.currentFrameHasEnvironment = true;
    return Result<void>::Ok();
}

void DestroyPreviewEntity(scene::SceneWorld* sceneWorld, ecs::EntityHandle& entity) noexcept {
    if (sceneWorld != nullptr && !entity.IsNull()) {
        (void)sceneWorld->DestroyEntity(entity);
    }
    entity = ecs::EntityHandle::Null();
}

void DestroyPreviewSceneEntities(auto& impl) noexcept {
    DestroyPreviewEntity(impl.sceneWorld, impl.previewEnvironmentEntity);
    DestroyPreviewEntity(impl.sceneWorld, impl.previewLightEntity);
    DestroyPreviewEntity(impl.sceneWorld, impl.previewCameraEntity);
    DestroyPreviewEntity(impl.sceneWorld, impl.previewMeshEntity);
    impl.previewBootstrapped = false;
}

auto RegisterPreviewScene(ScenePreviewRenderPath::Impl& impl) -> Result<void> {
    if (impl.previewBootstrapped) {
        return Result<void>::Ok();
    }

    const auto textureAssetId = core::GenerateAssetIdV4();
    const auto materialAssetId = core::GenerateAssetIdV4();
    const auto meshAssetId = core::GenerateAssetIdV4();
    const auto environmentAssetId = scene_renderer::kDefaultEnvironmentAssetId;

    std::vector<std::byte> whitePixel(4);
    whitePixel[0] = static_cast<std::byte>(255);
    whitePixel[1] = static_cast<std::byte>(255);
    whitePixel[2] = static_cast<std::byte>(255);
    whitePixel[3] = static_cast<std::byte>(255);

    resource::TextureResource whiteTex(1, 1, resource::TextureFormat::R8G8B8A8_UNorm,
                                       std::move(whitePixel));

    resource::MaterialTextureSlots slots;
    slots.albedoMap.assetId = textureAssetId;

    resource::MaterialResource defaultMat({1.0F, 1.0F, 1.0F, 1.0F}, 0.0F, 0.5F, 1.0F,
                                          {0.0F, 0.0F, 0.0F}, std::move(slots));

    std::vector<resource::StaticMeshVertex> vertices = {
        {{0.0F, -0.5F, 0.0F}, {0.0F, 0.0F, 1.0F}, {0.0F, 0.0F}, {1.0F, 0.0F, 0.0F, 1.0F}},
        {{0.5F, 0.5F, 0.0F}, {0.0F, 0.0F, 1.0F}, {1.0F, 0.0F}, {1.0F, 0.0F, 0.0F, 1.0F}},
        {{-0.5F, 0.5F, 0.0F}, {0.0F, 0.0F, 1.0F}, {0.0F, 1.0F}, {1.0F, 0.0F, 0.0F, 1.0F}},
    };
    std::vector<std::uint32_t> indices = {0, 1, 2};
    std::vector<resource::MeshResource::SubMesh> subMeshes = {
        {.indexOffset = 0, .indexCount = 3, .materialSlot = 0},
    };

    resource::MeshResource triangleMesh(std::move(vertices), std::move(indices),
                                        std::move(subMeshes));

    auto writeResult = WriteSampleResources(impl, triangleMesh, whiteTex, defaultMat);
    if (writeResult.IsErr()) {
        return writeResult;
    }

    io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/sample";
    mountDesc.physicalRoot = impl.sampleTempDir;
    auto vfsMountResult = impl.vfs->Mount(mountDesc);
    if (vfsMountResult.IsErr()) {
        return Result<void>::Err(vfsMountResult.GetError(),
                                 std::string(vfsMountResult.GetMessage()));
    }
    impl.sampleVfsMounted = true;

    auto manifest = MakeSampleManifest(meshAssetId, textureAssetId, materialAssetId);
    auto mountResult = resource::MountAssetManifest(
        manifest, *impl.assetRegistry, resource::ManifestMountDesc{.virtualRoot = "/sample"});
    if (mountResult.IsErr()) {
        return Result<void>::Err(mountResult.GetError(), std::string(mountResult.GetMessage()));
    }
    impl.sampleMeshAssetId = meshAssetId;
    impl.sampleTextureAssetId = textureAssetId;
    impl.sampleMaterialAssetId = materialAssetId;
    impl.sampleEnvironmentAssetId = environmentAssetId;

    auto loadPlanResult = resource::BuildLoadPlan(mountResult.Unwrap());
    if (loadPlanResult.IsErr()) {
        return Result<void>::Err(loadPlanResult.GetError(),
                                 std::string(loadPlanResult.GetMessage()));
    }

    auto loadResult = LoadSampleResources(impl, loadPlanResult.Unwrap());
    if (loadResult.IsErr()) {
        return loadResult;
    }
    auto environmentLoadResult = EnsureDefaultEnvironmentLoaded(impl);
    if (environmentLoadResult.IsErr()) {
        return Result<void>::Err(environmentLoadResult.GetError(),
                                 std::string(environmentLoadResult.GetMessage()));
    }

    auto meshEntityResult = impl.sceneWorld->CreateEntity();
    if (meshEntityResult.IsErr()) {
        return Result<void>::Err(meshEntityResult.GetError(),
                                 "Scene preview: failed to create mesh entity: " +
                                     std::string(meshEntityResult.GetMessage()));
    }
    auto meshEntity = meshEntityResult.Unwrap();
    impl.previewMeshEntity = meshEntity;
    auto transformResult = impl.world->GetComponent<scene::Transform>(meshEntity);
    if (transformResult.IsErr()) {
        return Result<void>::Err(transformResult.GetError(),
                                 "Scene preview mesh entity missing Transform: " +
                                     std::string(transformResult.GetMessage()));
    }
    transformResult.Unwrap().get().position = math::float3{0.0F, 0.0F, 0.0F};

    auto& meshRenderer = impl.world->AddComponent<scene::MeshRenderer>(meshEntity).Unwrap().get();
    meshRenderer.meshRef.assetId = meshAssetId;
    meshRenderer.materialRef.assetId = materialAssetId;
    meshRenderer.visible = true;

    auto cameraEntityResult = impl.sceneWorld->CreateEntity();
    if (cameraEntityResult.IsErr()) {
        return Result<void>::Err(cameraEntityResult.GetError(),
                                 "Scene preview: failed to create camera entity: " +
                                     std::string(cameraEntityResult.GetMessage()));
    }
    auto cameraEntity = cameraEntityResult.Unwrap();
    impl.previewCameraEntity = cameraEntity;
    auto cameraTransformResult = impl.world->GetComponent<scene::Transform>(cameraEntity);
    if (cameraTransformResult.IsErr()) {
        return Result<void>::Err(cameraTransformResult.GetError(),
                                 "Scene preview camera entity missing Transform: " +
                                     std::string(cameraTransformResult.GetMessage()));
    }
    {
        auto& transform = cameraTransformResult.Unwrap().get();
        transform.position = math::float3{0.0F, 0.0F, 5.0F};
        transform.rotation = math::Quat::Identity();
    }
    auto& camera = impl.world->AddComponent<camera::CameraComponent>(cameraEntity).Unwrap().get();
    camera.projection = camera::ProjectionType::Perspective;
    camera.fovY = math::kPi / 4.0F;
    camera.nearPlane = 0.1F;
    camera.farPlane = 1000.0F;
    camera.priority = 0;
    camera.active = true;

    auto lightEntityResult = impl.sceneWorld->CreateEntity();
    if (lightEntityResult.IsErr()) {
        return Result<void>::Err(lightEntityResult.GetError(),
                                 "Scene preview: failed to create light entity: " +
                                     std::string(lightEntityResult.GetMessage()));
    }
    auto lightEntity = lightEntityResult.Unwrap();
    impl.previewLightEntity = lightEntity;
    auto& light = impl.world->AddComponent<scene::DirectionalLight>(lightEntity).Unwrap().get();
    light.directionTowardLight = math::float3{-0.35F, -0.8F, 0.45F};
    light.color = math::float3{1.0F, 0.96F, 0.9F};
    light.intensity = 3.0F;
    light.ambientStrength = 0.04F;

    auto environmentEntityResult = impl.sceneWorld->CreateEntity();
    if (environmentEntityResult.IsErr()) {
        return Result<void>::Err(environmentEntityResult.GetError(),
                                 "Scene preview: failed to create environment entity: " +
                                     std::string(environmentEntityResult.GetMessage()));
    }
    auto environmentEntity = environmentEntityResult.Unwrap();
    impl.previewEnvironmentEntity = environmentEntity;
    auto environmentComponentResult =
        impl.world->AddComponent<scene::EnvironmentComponent>(environmentEntity);
    if (environmentComponentResult.IsErr()) {
        return Result<void>::Err(environmentComponentResult.GetError(),
                                 "Scene preview: failed to add EnvironmentComponent: " +
                                     std::string(environmentComponentResult.GetMessage()));
    }
    auto& environmentComponent = environmentComponentResult.Unwrap().get();
    environmentComponent.environment.assetId = environmentAssetId;
    environmentComponent.isActive = true;

    impl.previewBootstrapped = true;
    return Result<void>::Ok();
}

void DestroySceneColor(auto& impl) noexcept {
    if (impl.device != nullptr && impl.sceneColor.IsValid()) {
        impl.device->DestroyTexture(impl.sceneColor);
        impl.sceneColor.Reset();
    }
    impl.sceneColorWidth = 0;
    impl.sceneColorHeight = 0;
}

void DestroySceneDepth(auto& impl) noexcept {
    if (impl.device != nullptr && impl.sceneDepth.IsValid()) {
        impl.device->DestroyTexture(impl.sceneDepth);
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
    desc.debugName = "scene_preview_scene_color";

    auto textureResult = impl.device->CreateTexture(desc);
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
    desc.debugName = "scene_preview_scene_depth";

    auto textureResult = impl.device->CreateTexture(desc);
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
    if (impl.device != nullptr && impl.viewportColor.IsValid()) {
        impl.device->DestroyTexture(impl.viewportColor);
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
    desc.debugName = "scene_preview_viewport_color";
    auto textureResult = impl.device->CreateTexture(desc);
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
    const rhi::Format targetFormat =
        impl.output == SceneViewportOutput::ViewportTexture ? kViewportColorFormat : impl.fbFormat;
    if (impl.tonemapResources.outputFormat == targetFormat &&
        impl.tonemapResources.pipeline.IsValid()) {
        return Result<void>::Ok();
    }
    if (impl.tonemapResources.pipeline.IsValid()) {
        impl.device->WaitIdle();
    }
    postprocess::DestroyTonemapPassResources(*impl.device, impl.tonemapResources);

    postprocess::TonemapPassCreateDesc desc;
    desc.vertexShaderSpirv = impl.tonemapVertSpirv;
    desc.fragmentShaderSpirv = impl.tonemapFragSpirv;
    desc.outputFormat = targetFormat;
    auto resources = postprocess::CreateTonemapPassResources(*impl.device, desc);
    if (resources.IsErr()) {
        return Result<void>::Err(resources.GetError(),
                                 "Tonemap resources: " + std::string(resources.GetMessage()));
    }
    impl.tonemapResources = resources.Unwrap();
    return Result<void>::Ok();
}

auto BindTonemapInput(auto& impl) -> Result<void> {
    auto bindResult =
        postprocess::BindTonemapPassInput(*impl.device, impl.tonemapResources, impl.sceneColor);
    if (bindResult.IsErr()) {
        return Result<void>::Err(bindResult.GetError(),
                                 "Tonemap input: " + std::string(bindResult.GetMessage()));
    }
    return Result<void>::Ok();
}

auto ValidateScenePreviewContext(const EngineContext& context,
                                 ScenePreviewCameraSource cameraSource) -> Result<void> {
    if (!context.window) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing Window");
    }
    auto renderDeviceResult = ValidateRenderDeviceContext(context);
    if (renderDeviceResult.IsErr()) {
        return renderDeviceResult;
    }
    if (!context.vfs || !context.assetRegistry || !context.resourceRegistry) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EngineContext is missing resource services");
    }
    if (!context.world || !context.sceneWorld || !context.computeWorldTransforms) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing scene services");
    }
    if (cameraSource == ScenePreviewCameraSource::EcsWorldCamera && !context.cameraSystem) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing CameraSystem");
    }
    if (!context.jobSystem) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing JobSystem");
    }
    return Result<void>::Ok();
}

auto ScenePreviewRenderPath::Create(EngineContext& context, const std::string& shaderDir,
                                    ScenePreviewCreateOptions options)
    -> Result<std::unique_ptr<ScenePreviewRenderPath>> {
    auto contextResult = ValidateScenePreviewContext(context, options.cameraSource);
    if (contextResult.IsErr()) {
        return Result<std::unique_ptr<ScenePreviewRenderPath>>::Err(
            contextResult.GetError(), std::string(contextResult.GetMessage()));
    }

    auto path = std::make_unique<ScenePreviewRenderPath>();
    auto impl = std::make_unique<Impl>();
    impl->device = context.rhiDevice;
    impl->bridge = context.gpuBridge;
    impl->vfs = context.vfs;
    impl->world = context.world;
    impl->assetRegistry = context.assetRegistry;
    impl->resourceRegistry = context.resourceRegistry;
    impl->jobSystem = context.jobSystem;
    impl->sceneWorld = context.sceneWorld;
    impl->cameraSystem = context.cameraSystem;
    impl->computeWorldTransforms = context.computeWorldTransforms;
    impl->output = options.output;
    impl->cameraSource = options.cameraSource;

    auto fail = [&path,
                 &impl](ErrorCode error,
                        std::string message) -> Result<std::unique_ptr<ScenePreviewRenderPath>> {
        path->impl_ = std::move(impl);
        path->DestroyImpl();
        return Result<std::unique_ptr<ScenePreviewRenderPath>>::Err(error, std::move(message));
    };

    auto& device = *impl->device;

    // Scene preview always renders with depth, so it requires a negotiated format.
    impl->sceneDepthFormat = device.GetPreferredDepthFormat();
    if (impl->sceneDepthFormat == rhi::Format::Undefined) {
        return fail(ErrorCode::InvalidData,
                    "ScenePreviewRenderPath requires a depth attachment format, but the device "
                    "supports none of the preferred depth formats");
    }

    auto vertResult = LoadShaderModule(device, shaderDir, "scene.vert.spv",
                                       rhi::ShaderStage::Vertex, "scene_vert");
    if (vertResult.IsErr()) {
        return fail(vertResult.GetError(), std::string(vertResult.GetMessage()));
    }
    impl->vertShader = vertResult.Unwrap();

    auto fragResult = LoadShaderModule(device, shaderDir, "scene.frag.spv",
                                       rhi::ShaderStage::Fragment, "scene_frag");
    if (fragResult.IsErr()) {
        return fail(fragResult.GetError(), std::string(fragResult.GetMessage()));
    }
    impl->fragShader = fragResult.Unwrap();

    auto skyboxVertResult = LoadShaderModule(device, shaderDir, "skybox.vert.spv",
                                             rhi::ShaderStage::Vertex, "skybox_vert");
    if (skyboxVertResult.IsErr()) {
        return fail(skyboxVertResult.GetError(), std::string(skyboxVertResult.GetMessage()));
    }
    impl->skyboxVertShader = skyboxVertResult.Unwrap();

    auto skyboxFragResult = LoadShaderModule(device, shaderDir, "skybox.frag.spv",
                                             rhi::ShaderStage::Fragment, "skybox_frag");
    if (skyboxFragResult.IsErr()) {
        return fail(skyboxFragResult.GetError(), std::string(skyboxFragResult.GetMessage()));
    }
    impl->skyboxFragShader = skyboxFragResult.Unwrap();

    auto tonemapVert = ReadShaderBytes(shaderDir, "postprocess", "tonemap.vert.spv");
    if (tonemapVert.IsErr()) {
        return fail(tonemapVert.GetError(), std::string(tonemapVert.GetMessage()));
    }
    impl->tonemapVertSpirv = std::move(tonemapVert).Unwrap();

    auto tonemapFrag = ReadShaderBytes(shaderDir, "postprocess", "tonemap.frag.spv");
    if (tonemapFrag.IsErr()) {
        return fail(tonemapFrag.GetError(), std::string(tonemapFrag.GetMessage()));
    }
    impl->tonemapFragSpirv = std::move(tonemapFrag).Unwrap();

    {
        std::array<rhi::BindGroupLayoutEntry, 1> frameBindings{{
            {.binding = 0,
             .type = rhi::BindingType::UniformBuffer,
             .stages = rhi::ShaderStageMask::Vertex | rhi::ShaderStageMask::Fragment},
        }};
        rhi::BindGroupLayoutDesc frameDesc;
        frameDesc.bindings = frameBindings;
        frameDesc.debugName = "scene_frame_layout";

        auto layoutResult = device.CreateBindGroupLayout(frameDesc);
        if (layoutResult.IsErr()) {
            return fail(layoutResult.GetError(), std::string(layoutResult.GetMessage()));
        }
        impl->frameBindGroupLayout = layoutResult.Unwrap();
    }

    {
        std::array<rhi::BindGroupLayoutEntry, 5> materialBindings{{
            {.binding = 0,
             .type = rhi::BindingType::UniformBuffer,
             .stages = rhi::ShaderStageMask::Fragment},
            {.binding = 1,
             .type = rhi::BindingType::CombinedImageSampler,
             .stages = rhi::ShaderStageMask::Fragment},
            {.binding = 2,
             .type = rhi::BindingType::CombinedImageSampler,
             .stages = rhi::ShaderStageMask::Fragment},
            {.binding = 3,
             .type = rhi::BindingType::CombinedImageSampler,
             .stages = rhi::ShaderStageMask::Fragment},
            {.binding = 4,
             .type = rhi::BindingType::CombinedImageSampler,
             .stages = rhi::ShaderStageMask::Fragment},
        }};
        rhi::BindGroupLayoutDesc materialDesc;
        materialDesc.bindings = materialBindings;
        materialDesc.debugName = "scene_material_layout";

        auto layoutResult = device.CreateBindGroupLayout(materialDesc);
        if (layoutResult.IsErr()) {
            return fail(layoutResult.GetError(), std::string(layoutResult.GetMessage()));
        }
        impl->materialBindGroupLayout = layoutResult.Unwrap();
    }

    {
        auto layoutResult = scene_renderer::CreateEnvironmentBindGroupLayout(device);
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
    auto uboResult = device.CreateBuffer(uboDesc);
    if (uboResult.IsErr()) {
        return fail(uboResult.GetError(), std::string(uboResult.GetMessage()));
    }
    impl->frameUBO = uboResult.Unwrap();

    auto bindGroupResult = device.AllocateBindGroup(impl->frameBindGroupLayout);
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
    auto updateResult = device.UpdateBindGroup(writes);
    if (updateResult.IsErr()) {
        return fail(updateResult.GetError(), std::string(updateResult.GetMessage()));
    }

    std::array<rhi::BindGroupLayoutHandle, 3> bindGroupLayouts{impl->frameBindGroupLayout,
                                                               impl->materialBindGroupLayout,
                                                               impl->environmentBindGroupLayout};
    rhi::PushConstantRange pcRange;
    pcRange.stages = rhi::ShaderStageMask::Vertex;
    pcRange.offset = 0;
    pcRange.size = 64;
    std::array<rhi::PushConstantRange, 1> pcRanges{pcRange};

    rhi::PipelineLayoutDesc layoutDesc;
    layoutDesc.bindGroupLayouts = bindGroupLayouts;
    layoutDesc.pushConstantRanges = pcRanges;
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

    if (impl->output == SceneViewportOutput::ViewportTexture) {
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
        .stride = resource::MeshResource::GetVertexStride(),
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

    impl->textureCache = std::make_unique<scene_renderer::GpuTextureCache>(device, *impl->bridge);
    impl->meshCache = std::make_unique<scene_renderer::GpuMeshCache>(device, *impl->bridge);
    impl->materialCache = std::make_unique<scene_renderer::GpuMaterialCache>(
        device, *impl->bridge, impl->materialBindGroupLayout);
    impl->environmentCache = std::make_unique<scene_renderer::GpuEnvironmentCache>(
        device, *impl->bridge, impl->environmentBindGroupLayout);
    impl->renderCameraSystem = std::make_unique<scene_renderer::RenderCameraSystem>(*impl->world);
    impl->renderLightingSystem =
        std::make_unique<scene_renderer::RenderLightingSystem>(*impl->world);
    impl->renderEnvironmentSystem =
        std::make_unique<scene_renderer::RenderEnvironmentSystem>(*impl->world);
    impl->sceneRenderer = std::make_unique<scene_renderer::SceneRenderer>(
        *impl->world, *impl->resourceRegistry, *impl->assetRegistry, *impl->meshCache,
        *impl->textureCache, *impl->materialCache);
    impl->cullingSystem = std::make_unique<scene_renderer::CullingSystem>(
        *impl->world, *impl->assetRegistry, *impl->resourceRegistry, *impl->jobSystem);

    // Build the sequential scheduler now that every system exists. External
    // editor cameras intentionally bypass CameraSystem: the editor owns camera
    // state and submits SceneCameraView each frame instead of creating a scene
    // CameraComponent entity that serializer would need to special-case.
    if (impl->computeWorldTransforms == nullptr) {
        return fail(ErrorCode::InvalidData,
                    "Scene preview requires computeWorldTransforms in context");
    }
    impl->scheduler = std::make_unique<ecs::Scheduler>(*impl->world);
    impl->scheduler->RegisterSystem(ecs::Stage::PostUpdate, *impl->computeWorldTransforms);
    std::optional<ecs::SystemId> cameraId;
    if (impl->cameraSource == ScenePreviewCameraSource::EcsWorldCamera) {
        if (impl->cameraSystem == nullptr) {
            return fail(ErrorCode::InvalidData,
                        "Scene preview requires cameraSystem in EcsWorldCamera mode");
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
            return fail(depResult.GetError(), "Scene preview scheduler dependency failed: " +
                                                  std::string(depResult.GetMessage()));
        }
    }
    if (auto depResult = impl->scheduler->AddDependency(renderCameraId, renderLightingId);
        depResult.IsErr()) {
        return fail(depResult.GetError(), "Scene preview scheduler dependency failed: " +
                                              std::string(depResult.GetMessage()));
    }
    if (auto depResult = impl->scheduler->AddDependency(renderCameraId, renderEnvironmentId);
        depResult.IsErr()) {
        return fail(depResult.GetError(), "Scene preview scheduler dependency failed: " +
                                              std::string(depResult.GetMessage()));
    }
    if (auto buildResult = impl->scheduler->Build(); buildResult.IsErr()) {
        return fail(buildResult.GetError(), "Scene preview scheduler build failed: " +
                                                std::string(buildResult.GetMessage()));
    }

    if (options.bootstrapSampleScene) {
        auto bootstrapResult = RegisterPreviewScene(*impl);
        if (bootstrapResult.IsErr()) {
            return fail(bootstrapResult.GetError(), std::string(bootstrapResult.GetMessage()));
        }
    }

    log::Write(log::Level::Info, kLogCategory, "Scene preview render path created (%ux%u)",
               impl->fbWidth, impl->fbHeight);

    path->impl_ = std::move(impl);
    return Result<std::unique_ptr<ScenePreviewRenderPath>>::Ok(std::move(path));
}

ScenePreviewRenderPath::ScenePreviewRenderPath() noexcept = default;

ScenePreviewRenderPath::~ScenePreviewRenderPath() {
    DestroyImpl();
}

void ScenePreviewRenderPath::DestroyImpl() noexcept {
    if (!impl_ || !impl_->device) {
        return;
    }

    auto* device = impl_->device;
    device->WaitIdle();
    impl_->sceneRenderer.reset();
    impl_->cullingSystem.reset();
    impl_->environmentCache.reset();
    impl_->renderLightingSystem.reset();
    impl_->renderEnvironmentSystem.reset();
    impl_->renderCameraSystem.reset();
    impl_->materialCache.reset();
    impl_->meshCache.reset();
    impl_->textureCache.reset();
    DestroyPreviewSceneEntities(*impl_);

    if (impl_->resourceRegistry) {
        if (!impl_->brdfLutHandle.IsNull()) {
            (void)impl_->resourceRegistry->Unload<resource::TextureResource>(impl_->brdfLutHandle);
            impl_->brdfLutHandle = {};
        }
        if (!impl_->sampleEnvironmentHandle.IsNull()) {
            (void)impl_->resourceRegistry->Unload<resource::EnvironmentResource>(
                impl_->sampleEnvironmentHandle);
            impl_->sampleEnvironmentHandle = {};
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

    if (impl_->assetRegistry) {
        if (!impl_->sampleEnvironmentAssetId.IsNull()) {
            (void)impl_->assetRegistry->Unregister(impl_->sampleEnvironmentAssetId);
            impl_->sampleEnvironmentAssetId = {};
        }
        if (!impl_->sampleMaterialAssetId.IsNull()) {
            (void)impl_->assetRegistry->Unregister(impl_->sampleMaterialAssetId);
            impl_->sampleMaterialAssetId = {};
        }
        if (!impl_->sampleTextureAssetId.IsNull()) {
            (void)impl_->assetRegistry->Unregister(impl_->sampleTextureAssetId);
            impl_->sampleTextureAssetId = {};
        }
        if (!impl_->sampleMeshAssetId.IsNull()) {
            (void)impl_->assetRegistry->Unregister(impl_->sampleMeshAssetId);
            impl_->sampleMeshAssetId = {};
        }
    }

    if (impl_->vfs && impl_->sampleVfsMounted) {
        (void)impl_->vfs->Unmount("/sample");
        impl_->sampleVfsMounted = false;
    }

    if (impl_->frameBindGroup.IsValid()) {
        device->FreeBindGroup(impl_->frameBindGroup);
    }
    if (impl_->frameUBO.IsValid()) {
        device->DestroyBuffer(impl_->frameUBO);
    }

    postprocess::DestroyTonemapPassResources(*device, impl_->tonemapResources);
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
    if (!impl_->sampleTempDir.empty()) {
        std::error_code ec;
        std::filesystem::remove_all(impl_->sampleTempDir, ec);
        impl_->sampleTempDir.clear();
    }
    log::Write(log::Level::Info, kLogCategory, "Scene preview render path destroyed");
}

auto ScenePreviewRenderPath::Name() const noexcept -> std::string_view {
    return "scene";
}

auto ScenePreviewRenderPath::Tick(EngineContext& engine) -> Result<void> {
    auto contextResult = ValidateScenePreviewContext(engine, impl_->cameraSource);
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
                                 "Scene preview swapchain query failed: " +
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
    if (impl_->output == SceneViewportOutput::ViewportTexture) {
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
    if (impl_->cameraSource == ScenePreviewCameraSource::EcsWorldCamera) {
        aspectRatio = 16.0F / 9.0F;
    }
    if (impl_->fbWidth > 0 && impl_->fbHeight > 0) {
        aspectRatio = static_cast<float>(impl_->fbWidth) / static_cast<float>(impl_->fbHeight);
    }
    impl_->world->SetSingleton<scene::SceneViewport>(scene::SceneViewport{aspectRatio});

    if (impl_->cameraSource == ScenePreviewCameraSource::ExternalSceneCameraView) {
        if (impl_->pendingExternalCameraView.has_value()) {
            impl_->world->SetSingleton<scene::SceneCameraView>(*impl_->pendingExternalCameraView);
            impl_->pendingExternalCameraView.reset();
        } else {
            if (!impl_->externalCameraMissingLogged) {
                DUCT_LOG_WARN(kLogCategory, "ExternalSceneCameraView mode ticked without "
                                            "SetExternalCameraView; writing inactive camera view");
                impl_->externalCameraMissingLogged = true;
            }
            impl_->world->SetSingleton<scene::SceneCameraView>(scene::SceneCameraView{});
        }
    }

    // Run the sequential scheduler now that SceneViewport is set. It flushes world
    // transforms (PostUpdate) and runs the render-side extraction systems
    // in a deterministic order. In external camera mode, RenderCameraSystem reads
    // the SceneCameraView written above rather than a CameraSystem output.
    // cullingSystem and sceneRenderer follow as direct render-internal calls.
    if (auto execResult = impl_->scheduler->Execute(); execResult.IsErr()) {
        return Result<void>::Err(execResult.GetError(), "Scene preview scheduler execute failed: " +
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

    auto environmentResult = ResolveEnvironmentForFrame(*impl_);
    if (environmentResult.IsErr()) {
        return environmentResult;
    }

    auto viewDataResult = impl_->world->GetSingleton<scene_renderer::RenderViewData>();
    if (viewDataResult.IsErr()) {
        return Result<void>::Err(viewDataResult.GetError(), "Scene preview missing RenderViewData");
    }

    auto lightingDataResult = impl_->world->GetSingleton<scene_renderer::RenderLightingData>();
    if (lightingDataResult.IsErr()) {
        return Result<void>::Err(lightingDataResult.GetError(),
                                 "Scene preview missing RenderLightingData");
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
    auto uploadResult =
        impl_->bridge->UploadBuffer({.dst = impl_->frameUBO, .dstOffset = 0, .data = bytes});
    if (uploadResult.IsErr()) {
        return Result<void>::Err(uploadResult.GetError(), std::string(uploadResult.GetMessage()));
    }
    return Result<void>::Ok();
}

auto ScenePreviewRenderPath::BuildFrameGraph(RenderPathFrameContext& context) -> Result<void> {
    auto& builder = context.frameGraph.GetBuilder();
    impl_->sceneColorResource = builder.ImportTexture("SceneColor", impl_->sceneColor,
                                                      frame_graph::FrameGraphTextureDesc{
                                                          .width = impl_->sceneColorWidth,
                                                          .height = impl_->sceneColorHeight,
                                                          .format = kSceneColorFormat,
                                                          .debugName = "SceneColor",
                                                      });
    impl_->sceneDepthResource = builder.ImportTexture("SceneDepth", impl_->sceneDepth,
                                                      frame_graph::FrameGraphTextureDesc{
                                                          .width = impl_->sceneDepthWidth,
                                                          .height = impl_->sceneDepthHeight,
                                                          .format = impl_->sceneDepthFormat,
                                                          .debugName = "SceneDepth",
                                                      });
    impl_->viewportColorResource = frame_graph::kInvalidResourceHandle;

    auto scenePassResult = builder.BeginPass(
        "scene_color", frame_graph::PassType::Graphics,
        [this](frame_graph::ExecuteContext& ctx) -> Result<void> {
            const auto renderWidth = impl_->sceneColorWidth;
            const auto renderHeight = impl_->sceneColorHeight;

            rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
            renderingInfo.colorAttachment.target.texture = impl_->sceneColor;
            renderingInfo.colorAttachment.format = kSceneColorFormat;
            renderingInfo.colorAttachment.clearColor = {0.05F, 0.08F, 0.12F, 1.0F};
            renderingInfo.colorAttachment.finalState = rhi::ResourceState::ShaderRead;
            renderingInfo.renderWidth = renderWidth;
            renderingInfo.renderHeight = renderHeight;
            renderingInfo.hasDepth = true;
            renderingInfo.depthAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
            renderingInfo.depthAttachment.target.texture = impl_->sceneDepth;
            renderingInfo.depthAttachment.format = impl_->sceneDepthFormat;
            renderingInfo.depthAttachment.clearDepth = 1.0F;
            renderingInfo.depthAttachment.loadOp = rhi::LoadOp::Clear;
            renderingInfo.depthAttachment.storeOp = rhi::StoreOp::DontCare;
            renderingInfo.depthAttachment.finalState = rhi::ResourceState::DepthWrite;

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
                    ErrorCode::InvalidData,
                    "Scene preview environment bind group was not resolved before rendering"));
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

            const auto& drawCommands = impl_->sceneRenderer->GetDrawCommands();
            for (const auto& draw : drawCommands) {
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
    if (impl_->output == SceneViewportOutput::ViewportTexture) {
        impl_->viewportColorResource =
            builder.ImportTexture("ViewportColor", impl_->viewportColor,
                                  frame_graph::FrameGraphTextureDesc{
                                      .width = impl_->viewportColorWidth,
                                      .height = impl_->viewportColorHeight,
                                      .format = kViewportColorFormat,
                                      .debugName = "ViewportColor",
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
            .resource = builder.ImportBackbuffer("swapchain"),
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

void ScenePreviewRenderPath::OnFramebufferResized(EngineContext&, std::uint32_t width,
                                                  std::uint32_t height) {
    impl_->fbWidth = width;
    impl_->fbHeight = height;
}

void ScenePreviewRenderPath::Shutdown(EngineContext&) {
    DestroyImpl();
}

auto ScenePreviewRenderPath::GetViewportColor() const noexcept -> rhi::TextureHandle {
    return impl_ ? impl_->viewportColor : rhi::TextureHandle{};
}

auto ScenePreviewRenderPath::GetViewportColorWidth() const noexcept -> std::uint32_t {
    return impl_ ? impl_->viewportColorWidth : 0;
}

auto ScenePreviewRenderPath::GetViewportColorHeight() const noexcept -> std::uint32_t {
    return impl_ ? impl_->viewportColorHeight : 0;
}

auto ScenePreviewRenderPath::GetViewportColorFormat() const noexcept -> rhi::Format {
    return kViewportColorFormat;
}

auto ScenePreviewRenderPath::GetViewportColorFrameGraphResource() const noexcept
    -> frame_graph::ResourceHandle {
    return impl_ ? impl_->viewportColorResource : frame_graph::kInvalidResourceHandle;
}

auto ScenePreviewRenderPath::SetViewportRenderSize(std::uint32_t width, std::uint32_t height)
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

auto ScenePreviewRenderPath::SetExternalCameraView(const scene::SceneCameraView& view)
    -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetExternalCameraView: render path is not initialized");
    }
    if (impl_->cameraSource != ScenePreviewCameraSource::ExternalSceneCameraView) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "SetExternalCameraView is only valid in ExternalSceneCameraView mode");
    }
    impl_->pendingExternalCameraView = view;
    return Result<void>::Ok();
}

void ScenePreviewRenderPath::ClearViewportRenderSize() noexcept {
    impl_->hasRequestedSize = false;
    impl_->requestedWidth = 0;
    impl_->requestedHeight = 0;
}

} // namespace duct::app
