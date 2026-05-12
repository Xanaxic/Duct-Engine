#include "scene_preview_render_path.h"

#include "engine/camera/camera_component.h"
#include "engine/camera/camera_system.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/log/log.h"
#include "engine/core/math/constants.h"
#include "engine/core/math/geometry.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/quat.h"
#include "engine/core/math/vec2.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/ecs/world.h"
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
#include "engine/rendering/scene_renderer/draw_command.h"
#include "engine/rendering/scene_renderer/gpu_material_cache.h"
#include "engine/rendering/scene_renderer/gpu_mesh_cache.h"
#include "engine/rendering/scene_renderer/gpu_texture_cache.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/render_camera_system.h"
#include "engine/rendering/scene_renderer/scene_renderer.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_ref.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/viewport.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace duct::app {

static constexpr log::Category kLogCategory{"ScenePreviewRenderPath"};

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
                             const char* filename, rhi::ShaderStage stage,
                             const char* debugName) -> Result<rhi::ShaderHandle> {
    std::string path = shaderDir + "/scene_renderer/" + filename;
    auto spirv = ReadFile(path);
    if (spirv.IsErr()) {
        return Result<rhi::ShaderHandle>::Err(spirv.GetError(), std::string(spirv.GetMessage()));
    }
    auto spirvBytes = std::move(spirv).Unwrap();

    rhi::ShaderModuleDesc desc;
    desc.stage = stage;
    desc.spirv = spirvBytes;
    desc.debugName = debugName;
    return device.CreateShaderModule(desc);
}

// Frame uniform layout mirrored in scene.vert.glsl set=0 binding=0.
struct FrameUniforms {
    math::float4x4 viewProjection = math::float4x4::Identity();
};

struct ScenePreviewRenderPath::Impl {
    rhi::RHIDevice* device = nullptr;
    gpu::GPUResourceBridge* bridge = nullptr;
    ecs::World* world = nullptr;
    resource::AssetRegistry* assetRegistry = nullptr;
    resource::ResourceRegistry* resourceRegistry = nullptr;
    scene::SceneWorld* sceneWorld = nullptr;
    scene::ComputeWorldTransforms* computeTransforms = nullptr;
    camera::CameraSystem* cameraSystem = nullptr;

    rhi::ShaderHandle vertShader;
    rhi::ShaderHandle fragShader;
    rhi::DescriptorLayoutHandle set0DescriptorLayout;
    rhi::DescriptorLayoutHandle set1DescriptorLayout;
    rhi::PipelineHandle pipelineLayout;
    rhi::PipelineHandle pipeline;
    rhi::BufferHandle frameUBO;
    rhi::DescriptorSetHandle frameDescriptorSet;

    std::unique_ptr<scene_renderer::RenderCameraSystem> renderCameraSystem;
    std::unique_ptr<scene_renderer::SceneRenderer> sceneRenderer;
    std::unique_ptr<scene_renderer::GpuMaterialCache> materialCache;
    std::unique_ptr<scene_renderer::GpuMeshCache> meshCache;
    std::unique_ptr<scene_renderer::GpuTextureCache> textureCache;

    std::uint32_t fbWidth = 0;
    std::uint32_t fbHeight = 0;
    rhi::Format fbFormat = rhi::Format::Undefined;
    bool previewBootstrapped = false;
};

auto RegisterPreviewScene(ScenePreviewRenderPath::Impl& impl) -> Result<void> {
    if (impl.previewBootstrapped) {
        return Result<void>::Ok();
    }

    constexpr const char* kWhiteTexturePath = "/generated/scene_renderer_white.texture";
    constexpr const char* kDefaultMaterialPath = "/generated/scene_renderer_default.material";
    constexpr const char* kTriangleMeshPath = "/generated/scene_renderer_v0_triangle.mesh";
    const core::AssetId whiteTexAssetId{0xFFFFFFFF00000000ULL, 1};
    const core::AssetId defaultMatAssetId{0xFFFFFFFF00000000ULL, 2};
    const core::AssetId meshAssetId{0x0000000000000001ULL, 0x0000000000000000ULL};

    std::vector<std::byte> whitePixel(4);
    whitePixel[0] = static_cast<std::byte>(255);
    whitePixel[1] = static_cast<std::byte>(255);
    whitePixel[2] = static_cast<std::byte>(255);
    whitePixel[3] = static_cast<std::byte>(255);

    resource::TextureResource whiteTex(1, 1, resource::TextureFormat::R8G8B8A8_UNorm,
                                       std::move(whitePixel));

    auto texRegResult = impl.assetRegistry->RegisterAsset(
        whiteTexAssetId, kWhiteTexturePath,
        resource::ResourceTraits<resource::TextureResource>::GetTypeHash());
    if (texRegResult.IsErr()) {
        return Result<void>::Err(texRegResult.GetError(), std::string(texRegResult.GetMessage()));
    }

    auto texLoadResult =
        impl.resourceRegistry->RegisterLoaded<resource::TextureResource>(kWhiteTexturePath,
                                                                         std::move(whiteTex));
    if (texLoadResult.IsErr()) {
        return Result<void>::Err(texLoadResult.GetError(), std::string(texLoadResult.GetMessage()));
    }

    resource::MaterialTextureSlots slots;
    slots.albedoMap.assetId = whiteTexAssetId;

    resource::MaterialResource defaultMat({1.0F, 1.0F, 1.0F, 1.0F}, 0.0F, 0.5F, 1.0F,
                                          {0.0F, 0.0F, 0.0F}, std::move(slots));

    auto matRegResult = impl.assetRegistry->RegisterAsset(
        defaultMatAssetId, kDefaultMaterialPath,
        resource::ResourceTraits<resource::MaterialResource>::GetTypeHash());
    if (matRegResult.IsErr()) {
        return Result<void>::Err(matRegResult.GetError(), std::string(matRegResult.GetMessage()));
    }

    auto matLoadResult =
        impl.resourceRegistry->RegisterLoaded<resource::MaterialResource>(kDefaultMaterialPath,
                                                                          std::move(defaultMat));
    if (matLoadResult.IsErr()) {
        return Result<void>::Err(matLoadResult.GetError(), std::string(matLoadResult.GetMessage()));
    }

    std::vector<resource::StaticMeshVertex> vertices = {
        {{0.0F, -0.5F, 0.0F}, {0.0F, 0.0F, 1.0F}, {0.0F, 0.0F}, {1.0F, 0.0F, 0.0F, 1.0F}},
        {{0.5F, 0.5F, 0.0F}, {0.0F, 0.0F, 1.0F}, {1.0F, 0.0F}, {1.0F, 0.0F, 0.0F, 1.0F}},
        {{-0.5F, 0.5F, 0.0F}, {0.0F, 0.0F, 1.0F}, {0.0F, 1.0F}, {1.0F, 0.0F, 0.0F, 1.0F}},
    };
    std::vector<std::uint32_t> indices = {0, 1, 2};
    std::vector<resource::MeshResource::SubMesh> subMeshes = {
        {.indexOffset = 0, .indexCount = 3, .materialSlot = 0},
    };

    resource::MeshResource triangleMesh(std::move(vertices), std::move(indices), math::AABB{},
                                        std::move(subMeshes));

    auto meshRegResult = impl.assetRegistry->RegisterAsset(
        meshAssetId, kTriangleMeshPath,
        resource::ResourceTraits<resource::MeshResource>::GetTypeHash());
    if (meshRegResult.IsErr()) {
        return Result<void>::Err(meshRegResult.GetError(),
                                 std::string(meshRegResult.GetMessage()));
    }

    auto meshLoadResult =
        impl.resourceRegistry->RegisterLoaded<resource::MeshResource>(kTriangleMeshPath,
                                                                      std::move(triangleMesh));
    if (meshLoadResult.IsErr()) {
        return Result<void>::Err(meshLoadResult.GetError(),
                                 std::string(meshLoadResult.GetMessage()));
    }

    auto meshEntity = impl.sceneWorld->CreateEntity();
    auto transformResult = impl.world->GetComponent<scene::Transform>(meshEntity);
    if (transformResult.IsOk()) {
        auto& transform = transformResult.Unwrap().get();
        transform.position = math::float3{0.0F, 0.0F, 0.0F};
    }

    auto& meshRenderer = impl.world->AddComponent<scene::MeshRenderer>(meshEntity).Unwrap().get();
    meshRenderer.meshRef.assetId = meshAssetId;
    meshRenderer.materialRef.assetId = defaultMatAssetId;
    meshRenderer.visible = true;

    auto cameraEntity = impl.sceneWorld->CreateEntity();
    auto cameraTransformResult = impl.world->GetComponent<scene::Transform>(cameraEntity);
    if (cameraTransformResult.IsOk()) {
        auto& transform = cameraTransformResult.Unwrap().get();
        transform.position = math::float3{0.0F, 0.0F, 5.0F};
        transform.rotation = math::LookRotation(math::float3{0.0F, 0.0F, -1.0F},
                                                math::float3{0.0F, 1.0F, 0.0F});
    }
    auto& camera = impl.world->AddComponent<camera::CameraComponent>(cameraEntity).Unwrap().get();
    camera.projection = camera::ProjectionType::Perspective;
    camera.fovY = math::kPi / 4.0F;
    camera.nearPlane = 0.1F;
    camera.farPlane = 1000.0F;
    camera.priority = 0;
    camera.active = true;

    impl.previewBootstrapped = true;
    return Result<void>::Ok();
}

auto ScenePreviewRenderPath::Create(EngineContext& context, const std::string& shaderDir)
    -> Result<std::unique_ptr<ScenePreviewRenderPath>> {
    auto contextResult = ValidateRenderingContext(context);
    if (contextResult.IsErr()) {
        return Result<std::unique_ptr<ScenePreviewRenderPath>>::Err(
            contextResult.GetError(), std::string(contextResult.GetMessage()));
    }

    auto path = std::make_unique<ScenePreviewRenderPath>();
    auto impl = std::make_unique<Impl>();
    impl->device = context.rhiDevice;
    impl->bridge = context.gpuBridge;
    impl->world = context.world;
    impl->assetRegistry = context.assetRegistry;
    impl->resourceRegistry = context.resourceRegistry;
    impl->sceneWorld = context.sceneWorld;
    impl->computeTransforms = context.computeWorldTransforms;
    impl->cameraSystem = context.cameraSystem;

    auto fail = [&path, &impl](ErrorCode error, std::string message)
        -> Result<std::unique_ptr<ScenePreviewRenderPath>> {
        path->impl_ = std::move(impl);
        path->DestroyImpl();
        return Result<std::unique_ptr<ScenePreviewRenderPath>>::Err(error, std::move(message));
    };

    auto& device = *impl->device;

    auto vertResult = LoadShaderModule(device, shaderDir, "scene.vert.spv", rhi::ShaderStage::Vertex,
                                       "scene_vert");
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

    {
        std::array<rhi::DescriptorBindingDesc, 1> set0Bindings{{
            {.binding = 0,
             .type = rhi::DescriptorType::UniformBuffer,
             .stages = rhi::ShaderStageMask::Vertex | rhi::ShaderStageMask::Fragment},
        }};
        rhi::DescriptorLayoutDesc set0Desc;
        set0Desc.bindings = set0Bindings;
        set0Desc.debugName = "scene_frame_layout";

        auto layoutResult = device.CreateDescriptorLayout(set0Desc);
        if (layoutResult.IsErr()) {
            return fail(layoutResult.GetError(), std::string(layoutResult.GetMessage()));
        }
        impl->set0DescriptorLayout = layoutResult.Unwrap();
    }

    {
        std::array<rhi::DescriptorBindingDesc, 5> set1Bindings{{
            {.binding = 0,
             .type = rhi::DescriptorType::UniformBuffer,
             .stages = rhi::ShaderStageMask::Fragment},
            {.binding = 1,
             .type = rhi::DescriptorType::CombinedImageSampler,
             .stages = rhi::ShaderStageMask::Fragment},
            {.binding = 2,
             .type = rhi::DescriptorType::CombinedImageSampler,
             .stages = rhi::ShaderStageMask::Fragment},
            {.binding = 3,
             .type = rhi::DescriptorType::CombinedImageSampler,
             .stages = rhi::ShaderStageMask::Fragment},
            {.binding = 4,
             .type = rhi::DescriptorType::CombinedImageSampler,
             .stages = rhi::ShaderStageMask::Fragment},
        }};
        rhi::DescriptorLayoutDesc set1Desc;
        set1Desc.bindings = set1Bindings;
        set1Desc.debugName = "scene_material_layout";

        auto layoutResult = device.CreateDescriptorLayout(set1Desc);
        if (layoutResult.IsErr()) {
            return fail(layoutResult.GetError(), std::string(layoutResult.GetMessage()));
        }
        impl->set1DescriptorLayout = layoutResult.Unwrap();
    }

    rhi::BufferDesc uboDesc;
    uboDesc.size = sizeof(FrameUniforms);
    uboDesc.usage = rhi::BufferUsage::Uniform;
    uboDesc.memoryUsage = rhi::MemoryUsage::CpuToGpu;
    uboDesc.debugName = "scene_renderer_frame_ubo";
    auto uboResult = device.CreateBuffer(uboDesc);
    if (uboResult.IsErr()) {
        return fail(uboResult.GetError(), std::string(uboResult.GetMessage()));
    }
    impl->frameUBO = uboResult.Unwrap();

    auto dsResult = device.AllocateDescriptorSet(impl->set0DescriptorLayout);
    if (dsResult.IsErr()) {
        return fail(dsResult.GetError(), std::string(dsResult.GetMessage()));
    }
    impl->frameDescriptorSet = dsResult.Unwrap();

    std::array<rhi::DescriptorWrite, 1> writes{{
        rhi::DescriptorWrite{
            .set = impl->frameDescriptorSet,
            .binding = 0,
            .type = rhi::DescriptorType::UniformBuffer,
            .buffer = rhi::DescriptorBufferInfo{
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

    std::array<rhi::DescriptorLayoutHandle, 2> descLayouts{
        impl->set0DescriptorLayout, impl->set1DescriptorLayout};
    rhi::PushConstantRange pcRange;
    pcRange.stages = rhi::ShaderStageMask::Vertex;
    pcRange.offset = 0;
    pcRange.size = 64;
    std::array<rhi::PushConstantRange, 1> pcRanges{pcRange};

    rhi::PipelineLayoutDesc layoutDesc;
    layoutDesc.descriptorLayouts = descLayouts;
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
    pipelineDesc.colorAttachmentFormat = impl->fbFormat;
    pipelineDesc.topology = rhi::PrimitiveTopology::TriangleList;
    pipelineDesc.vertexBuffers = std::span<const rhi::VertexBufferLayoutDesc>(&vbLayout, 1);
    pipelineDesc.debugName = "scene_renderer_pipeline";

    auto pipelineResult = device.CreateGraphicsPipeline(pipelineDesc);
    if (pipelineResult.IsErr()) {
        return fail(pipelineResult.GetError(), std::string(pipelineResult.GetMessage()));
    }
    impl->pipeline = pipelineResult.Unwrap();

    impl->textureCache =
        std::make_unique<scene_renderer::GpuTextureCache>(device, *impl->bridge);
    impl->meshCache = std::make_unique<scene_renderer::GpuMeshCache>(device, *impl->bridge);
    impl->materialCache = std::make_unique<scene_renderer::GpuMaterialCache>(
        device, *impl->bridge, impl->set1DescriptorLayout);
    impl->renderCameraSystem =
        std::make_unique<scene_renderer::RenderCameraSystem>(*impl->world);
    impl->sceneRenderer = std::make_unique<scene_renderer::SceneRenderer>(
        *impl->world, *impl->resourceRegistry, *impl->assetRegistry, *impl->meshCache,
        *impl->textureCache, *impl->materialCache);

    auto bootstrapResult = RegisterPreviewScene(*impl);
    if (bootstrapResult.IsErr()) {
        return fail(bootstrapResult.GetError(), std::string(bootstrapResult.GetMessage()));
    }

    DUCT_LOG_INFO(kLogCategory, "Scene preview render path created (%ux%u)", impl->fbWidth,
                  impl->fbHeight);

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
    impl_->sceneRenderer.reset();
    impl_->renderCameraSystem.reset();
    impl_->materialCache.reset();
    impl_->meshCache.reset();
    impl_->textureCache.reset();

    if (impl_->frameDescriptorSet.IsValid()) {
        device->FreeDescriptorSet(impl_->frameDescriptorSet);
    }
    if (impl_->frameUBO.IsValid()) {
        device->DestroyBuffer(impl_->frameUBO);
    }

    device->DestroyGraphicsPipeline(impl_->pipeline);
    impl_->pipeline.Reset();
    device->DestroyPipelineLayout(impl_->pipelineLayout);
    impl_->pipelineLayout.Reset();

    if (impl_->set0DescriptorLayout.IsValid()) {
        device->DestroyDescriptorLayout(impl_->set0DescriptorLayout);
    }
    if (impl_->set1DescriptorLayout.IsValid()) {
        device->DestroyDescriptorLayout(impl_->set1DescriptorLayout);
    }

    device->DestroyShaderModule(impl_->fragShader);
    impl_->fragShader.Reset();
    device->DestroyShaderModule(impl_->vertShader);
    impl_->vertShader.Reset();

    impl_->device = nullptr;
    DUCT_LOG_INFO(kLogCategory, "Scene preview render path destroyed");
}

auto ScenePreviewRenderPath::Name() const noexcept -> std::string_view {
    return "scene";
}

auto ScenePreviewRenderPath::Tick(EngineContext& engine) -> Result<void> {
    auto contextResult = ValidateRenderingContext(engine);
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

    float aspectRatio = 16.0F / 9.0F;
    if (impl_->fbWidth > 0 && impl_->fbHeight > 0) {
        aspectRatio = static_cast<float>(impl_->fbWidth) / static_cast<float>(impl_->fbHeight);
    }
    impl_->world->SetSingleton<scene::SceneViewport>(scene::SceneViewport{aspectRatio});

    impl_->computeTransforms->OnUpdate();
    impl_->cameraSystem->OnUpdate();
    impl_->renderCameraSystem->OnUpdate();

    auto renderResult = impl_->sceneRenderer->OnUpdate();
    if (renderResult.IsErr()) {
        return Result<void>::Err(renderResult.GetError(), std::string(renderResult.GetMessage()));
    }

    auto viewDataResult = impl_->world->GetSingleton<scene_renderer::RenderViewData>();
    if (viewDataResult.IsErr()) {
        return Result<void>::Err(viewDataResult.GetError(), "Scene preview missing RenderViewData");
    }

    FrameUniforms frameUniforms;
    frameUniforms.viewProjection = viewDataResult.Unwrap().get().viewProjectionMatrix;
    auto bytes = std::as_bytes(std::span{&frameUniforms, 1});
    auto uploadResult =
        impl_->bridge->UploadBuffer({.dst = impl_->frameUBO, .dstOffset = 0, .data = bytes});
    if (uploadResult.IsErr()) {
        return Result<void>::Err(uploadResult.GetError(), std::string(uploadResult.GetMessage()));
    }
    return Result<void>::Ok();
}

auto ScenePreviewRenderPath::BuildFrameGraph(RenderPathFrameContext& context) -> Result<void> {
    context.frameGraph.AddPass({
        .name = "scene_render",
        .type = frame_graph::PassType::Graphics,
        .execute = [this](frame_graph::ExecuteContext& ctx) -> Result<void> {
            auto swapchainResult = ctx.device.GetSwapchain();
            if (swapchainResult.IsErr()) {
                return Result<void>::Err(swapchainResult.GetError(),
                                         "Scene pass: " +
                                             std::string(swapchainResult.GetMessage()));
            }
            const auto& swapchain = swapchainResult.Unwrap().get();

            const auto renderWidth = swapchain.GetWidth();
            const auto renderHeight = swapchain.GetHeight();

            rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.format = impl_->fbFormat;
            renderingInfo.colorAttachment.clearColor = {0.05F, 0.08F, 0.12F, 1.0F};
            renderingInfo.renderWidth = renderWidth;
            renderingInfo.renderHeight = renderHeight;

            auto renderBegin = ctx.commandList.BeginRendering(renderingInfo);
            if (renderBegin.IsErr()) return renderBegin;

            auto pipelineSet = ctx.commandList.SetPipeline(impl_->pipeline);
            if (pipelineSet.IsErr()) return pipelineSet;

            rhi::Viewport viewport{
                0.0F, 0.0F, static_cast<float>(renderWidth), static_cast<float>(renderHeight),
                0.0F, 1.0F};
            auto vpSet = ctx.commandList.SetViewport(viewport);
            if (vpSet.IsErr()) return vpSet;

            rhi::ScissorRect scissor{0, 0, renderWidth, renderHeight};
            auto scSet = ctx.commandList.SetScissor(scissor);
            if (scSet.IsErr()) return scSet;

            auto frameBind = ctx.commandList.BindDescriptorSet(
                0, impl_->pipelineLayout, impl_->frameDescriptorSet);
            if (frameBind.IsErr()) return frameBind;

            const auto& drawCommands = impl_->sceneRenderer->GetDrawCommands();
            for (const auto& draw : drawCommands) {
                auto vbSet = ctx.commandList.SetVertexBuffer(draw.vertexBuffer);
                if (vbSet.IsErr()) return vbSet;

                auto ibSet = ctx.commandList.SetIndexBuffer(draw.indexBuffer);
                if (ibSet.IsErr()) return ibSet;

                auto matBind = ctx.commandList.BindDescriptorSet(
                    1, impl_->pipelineLayout, draw.materialDescriptorSet);
                if (matBind.IsErr()) return matBind;

                auto modelSpan = std::as_bytes(std::span{&draw.model, 1});
                auto pcResult = ctx.commandList.PushConstants(
                    impl_->pipelineLayout, rhi::ShaderStageMask::Vertex, 0, modelSpan);
                if (pcResult.IsErr()) return pcResult;

                auto drawResult =
                    ctx.commandList.DrawIndexed(draw.indexCount, 1, draw.firstIndex,
                                                draw.vertexOffset);
                if (drawResult.IsErr()) return drawResult;
            }

            return ctx.commandList.EndRendering();
        },
    });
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

} // namespace duct::app
