#include "scene_render_path.h"

#include "draw_command.h"
#include "gpu_material_cache.h"
#include "gpu_mesh_cache.h"
#include "gpu_texture_cache.h"
#include "render_camera.h"
#include "render_camera_system.h"
#include "scene_renderer.h"

#include "engine/core/asset_id.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/core/math/constants.h"
#include "engine/core/math/geometry.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec2.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/gpu_upload/mesh_upload.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_descriptor.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_shader.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_ref.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/camera_view.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/viewport.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/ecs/world.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace duct::scene_renderer {

static constexpr duct::log::Category kLogCategory{"SceneRenderPath"};

// Helper: read a file into a byte vector.
static auto ReadFile(const std::string& path) -> duct::Result<std::vector<std::byte>> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        return duct::Result<std::vector<std::byte>>::Err(duct::ErrorCode::FileNotFound,
                                                         "Failed to open: " + path);
    }
    auto size = file.tellg();
    if (size <= 0) {
        return duct::Result<std::vector<std::byte>>::Err(duct::ErrorCode::FileCorrupted,
                                                         "Empty shader file: " + path);
    }
    file.seekg(0, std::ios::beg);
    std::vector<std::byte> buffer(static_cast<std::size_t>(size));
    if (!file.read(reinterpret_cast<char*>(buffer.data()), size)) {
        return duct::Result<std::vector<std::byte>>::Err(duct::ErrorCode::FileCorrupted,
                                                         "Failed to read: " + path);
    }
    return duct::Result<std::vector<std::byte>>::Ok(std::move(buffer));
}

// Helper: load a shader module from file.
static auto LoadShaderModule(duct::rhi::RHIDevice& device, const std::string& shaderDir,
                             const char* filename, duct::rhi::ShaderStage stage,
                             const char* debugName) -> duct::Result<duct::rhi::ShaderHandle> {
    std::string path = shaderDir + "/scene_renderer/" + filename;
    auto spirv = ReadFile(path);
    if (spirv.IsErr()) {
        return duct::Result<duct::rhi::ShaderHandle>::Err(spirv.GetError(),
                                                          std::string(spirv.GetMessage()));
    }
    auto spirvBytes = std::move(spirv).Unwrap();

    duct::rhi::ShaderModuleDesc desc;
    desc.stage = stage;
    desc.spirv = spirvBytes;
    desc.debugName = debugName;
    return device.CreateShaderModule(desc);
}

// Frame uniform layout mirrored in scene.vert.glsl set=0 binding=0.
struct FrameUniforms {
    duct::math::float4x4 viewProjection = duct::math::float4x4::Identity();
};

static auto BuildBootstrapSceneCameraView(float aspectRatio) -> duct::scene::SceneCameraView {
    constexpr duct::math::float3 kCameraPosition{0.0F, 0.0F, 5.0F};
    constexpr duct::math::float3 kCameraTarget{0.0F, 0.0F, 0.0F};
    constexpr duct::math::float3 kCameraUp{0.0F, 1.0F, 0.0F};

    auto viewResult = duct::math::float4x4::TryLookAt(kCameraPosition, kCameraTarget, kCameraUp);
    if (viewResult.IsErr()) {
        DUCT_LOG_WARN(kLogCategory, "Bootstrap camera view failed: %s",
                      std::string(viewResult.GetMessage()).c_str());
        return {};
    }

    auto projectionResult = duct::math::float4x4::TryPerspective(
        duct::math::kPi / 4.0F, aspectRatio, 0.1F, 1000.0F);
    if (projectionResult.IsErr()) {
        DUCT_LOG_WARN(kLogCategory, "Bootstrap camera projection failed: %s",
                      std::string(projectionResult.GetMessage()).c_str());
        return {};
    }

    duct::scene::SceneCameraView viewData;
    viewData.hasActiveCamera = true;
    viewData.viewMatrix = std::move(viewResult).Unwrap();
    viewData.projectionMatrix = std::move(projectionResult).Unwrap();
    viewData.viewProjectionMatrix = viewData.projectionMatrix * viewData.viewMatrix;
    viewData.cameraPosition = kCameraPosition;
    return viewData;
}

struct SceneRenderPath::Impl {
    duct::rhi::RHIDevice* device = nullptr;

    // Shader modules
    duct::rhi::ShaderHandle vertShader;
    duct::rhi::ShaderHandle fragShader;

    // Descriptor layouts
    duct::rhi::DescriptorLayoutHandle set0DescriptorLayout; // frame UBO
    duct::rhi::DescriptorLayoutHandle set1DescriptorLayout; // material UBO + sampler

    // Pipeline
    duct::rhi::PipelineHandle pipelineLayout;
    duct::rhi::PipelineHandle pipeline;

    // Frame UBO and descriptor set
    duct::rhi::BufferHandle frameUBO;
    duct::rhi::DescriptorSetHandle frameDescriptorSet;

    // GPU infrastructure
    std::unique_ptr<duct::gpu::GPUResourceBridge> bridge;

    // Resource system (order matters: VFS before ResourceRegistry)
    duct::io::VFS vfs;
    duct::resource::AssetRegistry assetRegistry;
    std::unique_ptr<duct::resource::ResourceRegistry> resourceRegistry;

    // ECS world
    duct::ecs::World world;
    std::unique_ptr<duct::scene::SceneWorld> sceneWorld;
    std::unique_ptr<duct::scene::ComputeWorldTransforms> computeTransforms;

    // Renderer systems (destroy order: renderer → material → mesh → texture)
    std::unique_ptr<RenderCameraSystem> cameraSystem;
    std::unique_ptr<SceneRenderer> sceneRenderer;
    std::unique_ptr<GpuMaterialCache> materialCache;
    std::unique_ptr<GpuMeshCache> meshCache;
    std::unique_ptr<GpuTextureCache> textureCache;

    // Swapchain info
    std::uint32_t fbWidth = 0;
    std::uint32_t fbHeight = 0;
    duct::rhi::Format fbFormat = duct::rhi::Format::Undefined;
};

// ── Create ──────────────────────────────────────────────────────────

auto SceneRenderPath::Create(duct::rhi::RHIDevice& device, const std::string& shaderDir)
    -> duct::Result<std::unique_ptr<SceneRenderPath>> {

    auto path = std::make_unique<SceneRenderPath>();
    auto impl = std::make_unique<Impl>();
    impl->device = &device;

    auto fail = [&impl](duct::ErrorCode error, std::string message)
        -> duct::Result<std::unique_ptr<SceneRenderPath>> {
        SceneRenderPath::DestroyImpl(*impl);
        return duct::Result<std::unique_ptr<SceneRenderPath>>::Err(error, std::move(message));
    };

    // 1. Create GPU bridge.
    auto bridgeResult = duct::gpu::GPUResourceBridge::Create(device);
    if (bridgeResult.IsErr()) {
        return fail(bridgeResult.GetError(), std::string(bridgeResult.GetMessage()));
    }
    impl->bridge = std::move(bridgeResult).Unwrap();

    // 2. Load shader modules.
    auto vertResult = LoadShaderModule(device, shaderDir, "scene.vert.spv",
                                       duct::rhi::ShaderStage::Vertex, "scene_vert");
    if (vertResult.IsErr()) {
        return fail(vertResult.GetError(), std::string(vertResult.GetMessage()));
    }
    impl->vertShader = vertResult.Unwrap();

    auto fragResult = LoadShaderModule(device, shaderDir, "scene.frag.spv",
                                       duct::rhi::ShaderStage::Fragment, "scene_frag");
    if (fragResult.IsErr()) {
        return fail(fragResult.GetError(), std::string(fragResult.GetMessage()));
    }
    impl->fragShader = fragResult.Unwrap();

    // 3. Create descriptor layouts.

    // Set 0: Frame UBO (Vertex | Fragment).
    {
        std::array<duct::rhi::DescriptorBindingDesc, 1> set0Bindings{{
            {.binding = 0,
             .type = duct::rhi::DescriptorType::UniformBuffer,
             .stages = duct::rhi::ShaderStageMask::Vertex | duct::rhi::ShaderStageMask::Fragment},
        }};
        duct::rhi::DescriptorLayoutDesc set0Desc;
        set0Desc.bindings = set0Bindings;
        set0Desc.debugName = "scene_frame_layout";

        auto layoutResult = device.CreateDescriptorLayout(set0Desc);
        if (layoutResult.IsErr()) {
            return fail(layoutResult.GetError(), std::string(layoutResult.GetMessage()));
        }
        impl->set0DescriptorLayout = std::move(layoutResult).Unwrap();
    }

    // Set 1: material UBO + albedo/normal/metallic-roughness/emissive samplers.
    {
        std::array<duct::rhi::DescriptorBindingDesc, 5> set1Bindings{{
            {.binding = 0,
             .type = duct::rhi::DescriptorType::UniformBuffer,
             .stages = duct::rhi::ShaderStageMask::Fragment},
            {.binding = 1,
             .type = duct::rhi::DescriptorType::CombinedImageSampler,
             .stages = duct::rhi::ShaderStageMask::Fragment},
            {.binding = 2,
             .type = duct::rhi::DescriptorType::CombinedImageSampler,
             .stages = duct::rhi::ShaderStageMask::Fragment},
            {.binding = 3,
             .type = duct::rhi::DescriptorType::CombinedImageSampler,
             .stages = duct::rhi::ShaderStageMask::Fragment},
            {.binding = 4,
             .type = duct::rhi::DescriptorType::CombinedImageSampler,
             .stages = duct::rhi::ShaderStageMask::Fragment},
        }};
        duct::rhi::DescriptorLayoutDesc set1Desc;
        set1Desc.bindings = set1Bindings;
        set1Desc.debugName = "scene_material_layout";

        auto layoutResult = device.CreateDescriptorLayout(set1Desc);
        if (layoutResult.IsErr()) {
            return fail(layoutResult.GetError(), std::string(layoutResult.GetMessage()));
        }
        impl->set1DescriptorLayout = std::move(layoutResult).Unwrap();
    }

    // 4. Create frame UBO.
    {
        duct::rhi::BufferDesc uboDesc;
        uboDesc.size = sizeof(FrameUniforms);
        uboDesc.usage = duct::rhi::BufferUsage::Uniform;
        uboDesc.memoryUsage = duct::rhi::MemoryUsage::CpuToGpu;
        uboDesc.debugName = "scene_renderer_frame_ubo";

        auto uboResult = device.CreateBuffer(uboDesc);
        if (uboResult.IsErr()) {
            return fail(uboResult.GetError(), std::string(uboResult.GetMessage()));
        }
        impl->frameUBO = std::move(uboResult).Unwrap();
    }

    // 5. Allocate and write frame descriptor set (set=0).
    {
        auto dsResult = device.AllocateDescriptorSet(impl->set0DescriptorLayout);
        if (dsResult.IsErr()) {
            return fail(dsResult.GetError(), std::string(dsResult.GetMessage()));
        }
        impl->frameDescriptorSet = std::move(dsResult).Unwrap();

        std::array<duct::rhi::DescriptorWrite, 1> writes{{
            duct::rhi::DescriptorWrite{
                .set = impl->frameDescriptorSet,
                .binding = 0,
                .type = duct::rhi::DescriptorType::UniformBuffer,
                .buffer = duct::rhi::DescriptorBufferInfo{
                    .buffer = impl->frameUBO,
                    .offset = 0,
                    .range = sizeof(FrameUniforms),
                },
            },
        }};

        auto updateResult = device.UpdateDescriptorSet(writes);
        if (updateResult.IsErr()) {
            return fail(updateResult.GetError(), std::string(updateResult.GetMessage()));
        }
    }

    // 6. Create pipeline layout with descriptor layouts + push constant range.
    {
        std::array<duct::rhi::DescriptorLayoutHandle, 2> descLayouts{
            impl->set0DescriptorLayout, impl->set1DescriptorLayout};

        duct::rhi::PushConstantRange pcRange;
        pcRange.stages = duct::rhi::ShaderStageMask::Vertex;
        pcRange.offset = 0;
        pcRange.size = 64; // sizeof(float4x4) model

        std::array<duct::rhi::PushConstantRange, 1> pcRanges{pcRange};

        duct::rhi::PipelineLayoutDesc layoutDesc;
        layoutDesc.descriptorLayouts = descLayouts;
        layoutDesc.pushConstantRanges = pcRanges;
        layoutDesc.debugName = "scene_renderer_layout";

        auto layoutResult = device.CreatePipelineLayout(layoutDesc);
        if (layoutResult.IsErr()) {
            return fail(layoutResult.GetError(), std::string(layoutResult.GetMessage()));
        }
        impl->pipelineLayout = layoutResult.Unwrap();
    }

    // 7. Query swapchain.
    auto swapchainResult = device.GetSwapchain();
    if (swapchainResult.IsErr()) {
        return fail(swapchainResult.GetError(), std::string(swapchainResult.GetMessage()));
    }
    const auto& swapchain = swapchainResult.Unwrap().get();
    impl->fbWidth = swapchain.GetWidth();
    impl->fbHeight = swapchain.GetHeight();
    impl->fbFormat = swapchain.GetFormat();

    // 8. Create graphics pipeline with 4 vertex attributes.
    {
        std::array<duct::rhi::VertexAttributeDesc, 4> attrs{{
            {.location = 0, .format = duct::rhi::VertexFormat::Float32x3, .offset = 0},
            {.location = 1, .format = duct::rhi::VertexFormat::Float32x3, .offset = 12},
            {.location = 2, .format = duct::rhi::VertexFormat::Float32x2, .offset = 24},
            {.location = 3, .format = duct::rhi::VertexFormat::Float32x4, .offset = 32},
        }};

        duct::rhi::VertexBufferLayoutDesc vbLayout{
            .binding = 0,
            .stride = duct::resource::MeshResource::GetVertexStride(),
            .attributes = std::span<const duct::rhi::VertexAttributeDesc>(attrs),
        };

        duct::rhi::GraphicsPipelineDesc pipelineDesc;
        pipelineDesc.vertexShader = impl->vertShader;
        pipelineDesc.fragmentShader = impl->fragShader;
        pipelineDesc.pipelineLayout = impl->pipelineLayout;
        pipelineDesc.colorAttachmentFormat = impl->fbFormat;
        pipelineDesc.topology = duct::rhi::PrimitiveTopology::TriangleList;
        pipelineDesc.vertexBuffers =
            std::span<const duct::rhi::VertexBufferLayoutDesc>(&vbLayout, 1);
        pipelineDesc.debugName = "scene_renderer_pipeline";

        auto pipelineResult = device.CreateGraphicsPipeline(pipelineDesc);
        if (pipelineResult.IsErr()) {
            return fail(pipelineResult.GetError(), std::string(pipelineResult.GetMessage()));
        }
        impl->pipeline = pipelineResult.Unwrap();
    }

    // 9. Initialize resource system.
    impl->resourceRegistry = std::make_unique<duct::resource::ResourceRegistry>(impl->vfs);

    // 10. Create ECS world and scene systems.
    impl->sceneWorld = std::make_unique<duct::scene::SceneWorld>(impl->world);
    impl->computeTransforms = std::make_unique<duct::scene::ComputeWorldTransforms>(impl->world);

    // 11. Create GPU caches (texture before mesh, material after texture).
    impl->textureCache = std::make_unique<GpuTextureCache>(device, *impl->bridge);
    impl->meshCache = std::make_unique<GpuMeshCache>(device, *impl->bridge);
    impl->materialCache = std::make_unique<GpuMaterialCache>(
        device, *impl->bridge, impl->set1DescriptorLayout);

    // 12. Create renderer systems.
    impl->cameraSystem = std::make_unique<RenderCameraSystem>(impl->world);
    impl->sceneRenderer = std::make_unique<SceneRenderer>(
        impl->world, *impl->resourceRegistry, impl->assetRegistry,
        *impl->meshCache, *impl->textureCache, *impl->materialCache);

    // 13. Bootstrap programmatic scene with textured material.
    {
        // 13a. Register white fallback texture.
        constexpr const char* kWhiteTexturePath = "/generated/scene_renderer_white.texture";
        const duct::core::AssetId whiteTexAssetId{0xFFFFFFFF00000000ULL, 1};

        std::vector<std::byte> whitePixel(4);
        whitePixel[0] = static_cast<std::byte>(255);
        whitePixel[1] = static_cast<std::byte>(255);
        whitePixel[2] = static_cast<std::byte>(255);
        whitePixel[3] = static_cast<std::byte>(255);

        duct::resource::TextureResource whiteTex(1, 1,
                                                  duct::resource::TextureFormat::R8G8B8A8_UNorm,
                                                  std::move(whitePixel));

        auto texRegResult = impl->assetRegistry.RegisterAsset(
            whiteTexAssetId, kWhiteTexturePath,
            duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeHash());
        if (texRegResult.IsErr()) {
            return fail(texRegResult.GetError(), std::string(texRegResult.GetMessage()));
        }

        auto texLoadResult =
            impl->resourceRegistry->RegisterLoaded<duct::resource::TextureResource>(
                kWhiteTexturePath, std::move(whiteTex));
        if (texLoadResult.IsErr()) {
            return fail(texLoadResult.GetError(), std::string(texLoadResult.GetMessage()));
        }

        // 13b. Register default material (white baseColor, albedo → white texture).
        constexpr const char* kDefaultMaterialPath = "/generated/scene_renderer_default.material";
        const duct::core::AssetId defaultMatAssetId{0xFFFFFFFF00000000ULL, 2};

        duct::resource::MaterialTextureSlots slots;
        slots.albedoMap.assetId = whiteTexAssetId;

        duct::resource::MaterialResource defaultMat({1.0f, 1.0f, 1.0f, 1.0f}, 0.0f, 0.5f, 1.0f,
                                                    {0.0f, 0.0f, 0.0f}, std::move(slots));

        auto matRegResult = impl->assetRegistry.RegisterAsset(
            defaultMatAssetId, kDefaultMaterialPath,
            duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeHash());
        if (matRegResult.IsErr()) {
            return fail(matRegResult.GetError(), std::string(matRegResult.GetMessage()));
        }

        auto matLoadResult =
            impl->resourceRegistry->RegisterLoaded<duct::resource::MaterialResource>(
                kDefaultMaterialPath, std::move(defaultMat));
        if (matLoadResult.IsErr()) {
            return fail(matLoadResult.GetError(), std::string(matLoadResult.GetMessage()));
        }

        // 13c. Create mesh (simple triangle).
        std::vector<duct::resource::StaticMeshVertex> vertices = {
            {{ 0.0F, -0.5F, 0.0F}, {0.0F, 0.0F, 1.0F}, {0.0F, 0.0F}, {1.0F, 0.0F, 0.0F, 1.0F}},
            {{ 0.5F,  0.5F, 0.0F}, {0.0F, 0.0F, 1.0F}, {1.0F, 0.0F}, {1.0F, 0.0F, 0.0F, 1.0F}},
            {{-0.5F,  0.5F, 0.0F}, {0.0F, 0.0F, 1.0F}, {0.0F, 1.0F}, {1.0F, 0.0F, 0.0F, 1.0F}},
        };
        std::vector<std::uint32_t> indices = {0, 1, 2};
        std::vector<duct::resource::MeshResource::SubMesh> subMeshes = {
            {.indexOffset = 0, .indexCount = 3, .materialSlot = 0},
        };

        duct::resource::MeshResource triangleMesh(std::move(vertices), std::move(indices),
                                                  duct::math::AABB{}, std::move(subMeshes));

        const duct::core::AssetId meshAssetId{0x0000000000000001ULL, 0x0000000000000000ULL};
        constexpr const char* kTriangleMeshPath = "generated/scene_renderer_v0_triangle.mesh";

        auto meshRegResult = impl->assetRegistry.RegisterAsset(
            meshAssetId, kTriangleMeshPath,
            duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeHash());
        if (meshRegResult.IsErr()) {
            return fail(meshRegResult.GetError(), std::string(meshRegResult.GetMessage()));
        }

        auto meshLoadResult =
            impl->resourceRegistry->RegisterLoaded<duct::resource::MeshResource>(
                kTriangleMeshPath, std::move(triangleMesh));
        if (meshLoadResult.IsErr()) {
            return fail(meshLoadResult.GetError(), std::string(meshLoadResult.GetMessage()));
        }

        // 13d. Create mesh entity.
        auto meshEntity = impl->sceneWorld->CreateEntity();
        {
            auto transformResult = impl->world.GetComponent<duct::scene::Transform>(meshEntity);
            if (transformResult.IsOk()) {
                auto& transform = transformResult.Unwrap().get();
                transform.position = duct::math::float3{0.0F, 0.0F, 0.0F};
            }
        }

        auto& meshRenderer =
            impl->world.AddComponent<duct::scene::MeshRenderer>(meshEntity).Unwrap().get();
        meshRenderer.meshRef.assetId = meshAssetId;
        meshRenderer.materialRef.assetId = defaultMatAssetId;
        meshRenderer.visible = true;

        // 13e. SceneRenderPath bootstraps a renderer-local SceneCameraView directly.
        // The full CameraSystem lives in duct_camera, which must remain above
        // duct_scene_renderer in the layer stack.
    }

    DUCT_LOG_INFO(kLogCategory, "Scene render path created (%ux%u)", impl->fbWidth, impl->fbHeight);

    path->impl_ = std::move(impl);
    return duct::Result<std::unique_ptr<SceneRenderPath>>::Ok(std::move(path));
}

// ── Constructor / Destructor ────────────────────────────────────────

SceneRenderPath::SceneRenderPath() noexcept = default;

void SceneRenderPath::DestroyImpl(Impl& impl) noexcept {
    if (!impl.device) return;

    auto* device = impl.device;

    // Destroy order: renderer → material → mesh → texture → frame → pipeline → shaders → bridge
    // Descriptor sets must outlive textures they reference.

    // 1. SceneRenderer releases DrawCommand refs to descriptor sets.
    impl.sceneRenderer.reset();
    impl.cameraSystem.reset();

    // 2. Material cache destroys descriptor sets (references texture handles).
    impl.materialCache.reset();

    // 3. Mesh cache destroys GPU mesh buffers.
    impl.meshCache.reset();

    // 4. Texture cache destroys textures AFTER descriptor sets that reference them.
    impl.textureCache.reset();

    // 5. Destroy frame descriptor set and UBO.
    if (impl.frameDescriptorSet.IsValid()) {
        device->FreeDescriptorSet(impl.frameDescriptorSet);
    }
    if (impl.frameUBO.IsValid()) {
        device->DestroyBuffer(impl.frameUBO);
    }

    // 6. Destroy pipeline.
    device->DestroyGraphicsPipeline(impl.pipeline);
    impl.pipeline.Reset();
    device->DestroyPipelineLayout(impl.pipelineLayout);
    impl.pipelineLayout.Reset();

    // 7. Destroy descriptor layouts.
    if (impl.set0DescriptorLayout.IsValid()) {
        device->DestroyDescriptorLayout(impl.set0DescriptorLayout);
    }
    if (impl.set1DescriptorLayout.IsValid()) {
        device->DestroyDescriptorLayout(impl.set1DescriptorLayout);
    }

    // 8. Destroy shaders.
    device->DestroyShaderModule(impl.fragShader);
    impl.fragShader.Reset();
    device->DestroyShaderModule(impl.vertShader);
    impl.vertShader.Reset();

    // 9. Remaining systems (in destruction order).
    impl.computeTransforms.reset();
    impl.sceneWorld.reset();
    impl.bridge.reset();
    impl.resourceRegistry.reset();
}

SceneRenderPath::~SceneRenderPath() {
    if (!impl_) return;

    DestroyImpl(*impl_);
    DUCT_LOG_INFO(kLogCategory, "Scene render path destroyed");
}

// ── BuildFrameGraph ─────────────────────────────────────────────────

void SceneRenderPath::BuildFrameGraph(duct::frame_graph::FrameGraph& graph) {
    auto swapchainResult = impl_->device->GetSwapchain();
    if (swapchainResult.IsOk()) {
        const auto& swapchain = swapchainResult.Unwrap().get();
        impl_->fbWidth = swapchain.GetWidth();
        impl_->fbHeight = swapchain.GetHeight();
        impl_->fbFormat = swapchain.GetFormat();
    } else {
        DUCT_LOG_WARN(kLogCategory, "Swapchain query failed before scene update: %s",
                     std::string(swapchainResult.GetMessage()).c_str());
    }

    // Update the shared scene camera snapshot consumed by RenderCameraSystem.
    float aspectRatio = 16.0F / 9.0F;
    if (impl_->fbWidth > 0 && impl_->fbHeight > 0) {
        aspectRatio = static_cast<float>(impl_->fbWidth) / static_cast<float>(impl_->fbHeight);
    }
    impl_->world.SetSingleton<duct::scene::SceneViewport>(
        duct::scene::SceneViewport{aspectRatio});
    impl_->world.SetSingleton<duct::scene::SceneCameraView>(
        BuildBootstrapSceneCameraView(aspectRatio));

    // Run ECS systems.
    impl_->computeTransforms->OnUpdate();
    impl_->cameraSystem->OnUpdate();

    // Run scene renderer to build draw command list.
    auto renderResult = impl_->sceneRenderer->OnUpdate();
    if (renderResult.IsErr()) {
        DUCT_LOG_WARN(kLogCategory, "SceneRenderer::OnUpdate failed: %s",
                     std::string(renderResult.GetMessage()).c_str());
        return;
    }

    // Upload frame UBO with current viewProjection.
    {
        auto viewDataResult = impl_->world.GetSingleton<RenderViewData>();
        if (viewDataResult.IsOk()) {
            FrameUniforms frameUniforms;
            frameUniforms.viewProjection = viewDataResult.Unwrap().get().viewProjectionMatrix;

            auto bytes = std::as_bytes(std::span{&frameUniforms, 1});
            auto uploadResult = impl_->bridge->UploadBuffer(
                {.dst = impl_->frameUBO, .dstOffset = 0, .data = bytes});
            if (uploadResult.IsErr()) {
                DUCT_LOG_WARN(kLogCategory, "Frame UBO upload failed: %s",
                             std::string(uploadResult.GetMessage()).c_str());
                return;
            }
        } else {
            DUCT_LOG_WARN(kLogCategory, "No RenderViewData for frame UBO upload");
            return;
        }
    }

    // Add single scene_render pass.
    graph.AddPass({
        .name = "scene_render",
        .type = duct::frame_graph::PassType::Graphics,
        .execute = [this](duct::frame_graph::ExecuteContext& ctx) -> duct::Result<void> {
            auto swapchainResult = ctx.device.GetSwapchain();
            if (swapchainResult.IsErr()) {
                return duct::Result<void>::Err(swapchainResult.GetError(),
                                               "Scene pass: " +
                                                   std::string(swapchainResult.GetMessage()));
            }
            const auto& swapchain = swapchainResult.Unwrap().get();

            const auto renderWidth = swapchain.GetWidth();
            const auto renderHeight = swapchain.GetHeight();

            duct::rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.format = impl_->fbFormat;
            renderingInfo.colorAttachment.clearColor = {0.05f, 0.08f, 0.12f, 1.0f};
            renderingInfo.renderWidth = renderWidth;
            renderingInfo.renderHeight = renderHeight;

            auto renderBegin = ctx.commandList.BeginRendering(renderingInfo);
            if (renderBegin.IsErr()) return renderBegin;

            auto pipelineSet = ctx.commandList.SetPipeline(impl_->pipeline);
            if (pipelineSet.IsErr()) return pipelineSet;

            duct::rhi::Viewport viewport{
                0.0f, 0.0f, static_cast<float>(renderWidth), static_cast<float>(renderHeight),
                0.0f, 1.0f};
            auto vpSet = ctx.commandList.SetViewport(viewport);
            if (vpSet.IsErr()) return vpSet;

            duct::rhi::ScissorRect scissor{0, 0, renderWidth, renderHeight};
            auto scSet = ctx.commandList.SetScissor(scissor);
            if (scSet.IsErr()) return scSet;

            // Bind frame descriptor set once (set=0).
            auto frameBind = ctx.commandList.BindDescriptorSet(
                0, impl_->pipelineLayout, impl_->frameDescriptorSet);
            if (frameBind.IsErr()) return frameBind;

            const auto& drawCommands = impl_->sceneRenderer->GetDrawCommands();

            for (const auto& draw : drawCommands) {
                auto vbSet = ctx.commandList.SetVertexBuffer(draw.vertexBuffer);
                if (vbSet.IsErr()) return vbSet;

                auto ibSet = ctx.commandList.SetIndexBuffer(draw.indexBuffer);
                if (ibSet.IsErr()) return ibSet;

                // Bind material descriptor set (set=1) per draw.
                auto matBind = ctx.commandList.BindDescriptorSet(
                    1, impl_->pipelineLayout, draw.materialDescriptorSet);
                if (matBind.IsErr()) return matBind;

                // Push model matrix via push constants.
                auto modelSpan = std::as_bytes(std::span{&draw.model, 1});
                auto pcResult = ctx.commandList.PushConstants(
                    impl_->pipelineLayout, duct::rhi::ShaderStageMask::Vertex, 0, modelSpan);
                if (pcResult.IsErr()) return pcResult;

                auto drawResult = ctx.commandList.DrawIndexed(
                    draw.indexCount, 1, draw.firstIndex, draw.vertexOffset);
                if (drawResult.IsErr()) return drawResult;
            }

            return ctx.commandList.EndRendering();
        },
    });
}

} // namespace duct::scene_renderer
