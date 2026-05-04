#include "scene_render_path.h"

#include "draw_command.h"
#include "gpu_mesh_cache.h"
#include "render_camera.h"
#include "render_camera_system.h"
#include "scene_renderer.h"

#include "engine/core/asset_id.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/core/math/geometry.h"
#include "engine/core/math/vec2.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/gpu_upload/mesh_upload.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_shader.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_ref.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/ecs/world.h"

#include <array>
#include <cstddef>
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

struct SceneRenderPath::Impl {
    duct::rhi::RHIDevice* device = nullptr;

    // Shader modules
    duct::rhi::ShaderHandle vertShader;
    duct::rhi::ShaderHandle fragShader;

    // Pipeline
    duct::rhi::PipelineHandle pipelineLayout;
    duct::rhi::PipelineHandle pipeline;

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

    // Renderer systems
    std::unique_ptr<RenderCameraSystem> cameraSystem;
    std::unique_ptr<GpuMeshCache> meshCache;
    std::unique_ptr<SceneRenderer> sceneRenderer;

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

    // 3. Create pipeline layout with push constant range (one 64-byte vertex-stage range for MVP).
    duct::rhi::PushConstantRange pcRange;
    pcRange.stages = duct::rhi::ShaderStageMask::Vertex;
    pcRange.offset = 0;
    pcRange.size = 64; // sizeof(float4x4)

    std::array<duct::rhi::PushConstantRange, 1> pcRanges{pcRange};
    duct::rhi::PipelineLayoutDesc layoutDesc;
    layoutDesc.pushConstantRanges = pcRanges;
    layoutDesc.debugName = "scene_renderer_layout";

    auto layoutResult = device.CreatePipelineLayout(layoutDesc);
    if (layoutResult.IsErr()) {
        return fail(layoutResult.GetError(), std::string(layoutResult.GetMessage()));
    }
    impl->pipelineLayout = layoutResult.Unwrap();

    // 4. Query swapchain.
    auto swapchainResult = device.GetSwapchain();
    if (swapchainResult.IsErr()) {
        return fail(swapchainResult.GetError(), std::string(swapchainResult.GetMessage()));
    }
    const auto& swapchain = swapchainResult.Unwrap().get();
    impl->fbWidth = swapchain.GetWidth();
    impl->fbHeight = swapchain.GetHeight();
    impl->fbFormat = swapchain.GetFormat();

    // 5. Create graphics pipeline.
    duct::rhi::VertexAttributeDesc attrs[]{
        {.location = 0, .format = duct::rhi::VertexFormat::Float32x3, .offset = 0},
    };
    duct::rhi::VertexBufferLayoutDesc vbLayout{
        .binding = 0,
        .stride = duct::resource::MeshResource::GetVertexStride(),
        .attributes = std::span<const duct::rhi::VertexAttributeDesc>(attrs, 1),
    };

    duct::rhi::GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = impl->vertShader;
    pipelineDesc.fragmentShader = impl->fragShader;
    pipelineDesc.pipelineLayout = impl->pipelineLayout;
    pipelineDesc.colorAttachmentFormat = impl->fbFormat;
    pipelineDesc.topology = duct::rhi::PrimitiveTopology::TriangleList;
    pipelineDesc.vertexBuffers = std::span<const duct::rhi::VertexBufferLayoutDesc>(&vbLayout, 1);
    pipelineDesc.debugName = "scene_renderer_pipeline";

    auto pipelineResult = device.CreateGraphicsPipeline(pipelineDesc);
    if (pipelineResult.IsErr()) {
        return fail(pipelineResult.GetError(), std::string(pipelineResult.GetMessage()));
    }
    impl->pipeline = pipelineResult.Unwrap();

    // 6. Initialize resource system.
    impl->resourceRegistry = std::make_unique<duct::resource::ResourceRegistry>(impl->vfs);

    // 7. Create ECS world and scene systems.
    impl->sceneWorld = std::make_unique<duct::scene::SceneWorld>(impl->world);
    impl->computeTransforms = std::make_unique<duct::scene::ComputeWorldTransforms>(impl->world);

    // 8. Create renderer systems.
    impl->meshCache = std::make_unique<GpuMeshCache>(device, *impl->bridge);
    impl->cameraSystem = std::make_unique<RenderCameraSystem>(impl->world);
    impl->sceneRenderer = std::make_unique<SceneRenderer>(
        impl->world, *impl->resourceRegistry, impl->assetRegistry, *impl->meshCache);

    // 9. Bootstrap programmatic scene.
    {
        // 9a. Create a mesh (simple triangle).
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

        // 9b. Create a stable AssetId.
        duct::core::AssetId meshAssetId{0x0000000000000001ULL, 0x0000000000000000ULL};

        // 9c. Register asset.
        auto regResult = impl->assetRegistry.RegisterAsset(
            meshAssetId, "generated/scene_renderer_v0_triangle.mesh",
            duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeHash());
        if (regResult.IsErr()) {
            return fail(regResult.GetError(), std::string(regResult.GetMessage()));
        }

        // 9d. Register loaded mesh resource.
        auto meshRegResult = impl->resourceRegistry->RegisterLoaded<duct::resource::MeshResource>(
            "generated/scene_renderer_v0_triangle.mesh", std::move(triangleMesh));
        if (meshRegResult.IsErr()) {
            return fail(meshRegResult.GetError(), std::string(meshRegResult.GetMessage()));
        }

        // 9e. Create mesh entity.
        // SceneWorld::CreateEntity already adds Transform, LocalToWorld, TransformDirty.
        auto meshEntity = impl->sceneWorld->CreateEntity();
        {
            auto transformResult = impl->world.GetComponent<duct::scene::Transform>(meshEntity);
            if (transformResult.IsOk()) {
                auto& transform = transformResult.Unwrap().get();
                transform.position = duct::math::float3{0.0F, 0.0F, 0.0F};
            }
        }

        // Add MeshRenderer.
        auto& meshRenderer = impl->world.AddComponent<duct::scene::MeshRenderer>(meshEntity).Unwrap().get();
        meshRenderer.meshRef.assetId = meshAssetId;
        meshRenderer.visible = true;
        // materialRef is left null for v0 (fragment shader uses hardcoded color).

        // 9f. Create camera entity.
        auto camEntity = impl->sceneWorld->CreateEntity();
        {
            auto camTransformResult = impl->world.GetComponent<duct::scene::Transform>(camEntity);
            if (camTransformResult.IsOk()) {
                auto& camTransform = camTransformResult.Unwrap().get();
                camTransform.position = duct::math::float3{0.0F, 0.0F, 5.0F};
            }
        }

        // Add RenderCamera component.
        auto& cam = impl->world.AddComponent<RenderCamera>(camEntity).Unwrap().get();
        cam.fovY = duct::math::kPi / 4.0F;
        cam.nearPlane = 0.1F;
        cam.farPlane = 1000.0F;
        cam.active = true;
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

    // 1. Destroy renderer systems (before GPU resources).
    impl.sceneRenderer.reset();
    impl.cameraSystem.reset();

    // 2. Destroy GPU mesh cache.
    impl.meshCache.reset();

    // 3. Destroy pipeline.
    device->DestroyGraphicsPipeline(impl.pipeline);
    impl.pipeline.Reset();
    device->DestroyPipelineLayout(impl.pipelineLayout);
    impl.pipelineLayout.Reset();

    // 4. Destroy shaders.
    device->DestroyShaderModule(impl.fragShader);
    impl.fragShader.Reset();
    device->DestroyShaderModule(impl.vertShader);
    impl.vertShader.Reset();

    // 5-7. GPU bridge, resource registry, ECS scene systems (in unique_ptr order).
    impl.computeTransforms.reset();
    impl.sceneWorld.reset();
    // bridge reset after meshCache (already done) but before resourceRegistry
    impl.bridge.reset();
    impl.resourceRegistry.reset();
    // vfs destroyed last via Impl destructor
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

    // Update viewport singleton for camera system.
    impl_->world.SetSingleton<RenderViewport>(RenderViewport{
        .aspect = impl_->fbWidth > 0 && impl_->fbHeight > 0
                      ? static_cast<float>(impl_->fbWidth) / static_cast<float>(impl_->fbHeight)
                      : 16.0F / 9.0F});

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

    // Add single scene_render pass.
    // Capture 'this' only — GetDrawCommands() is called inside the lambda to avoid
    // dangling references to a local variable.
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

            const auto& drawCommands = impl_->sceneRenderer->GetDrawCommands();

            for (const auto& draw : drawCommands) {
                auto vbSet = ctx.commandList.SetVertexBuffer(draw.vertexBuffer);
                if (vbSet.IsErr()) return vbSet;

                auto ibSet = ctx.commandList.SetIndexBuffer(draw.indexBuffer);
                if (ibSet.IsErr()) return ibSet;

                auto mvpSpan = std::as_bytes(std::span{&draw.modelViewProjection, 1});
                auto pcResult = ctx.commandList.PushConstants(
                    impl_->pipelineLayout, duct::rhi::ShaderStageMask::Vertex, 0, mvpSpan);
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
