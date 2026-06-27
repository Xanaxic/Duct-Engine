#include "triangle_render_path.h"

#include "engine/core/log/log.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_shader.h"
#include "engine/rendering/rhi/rhi_swapchain.h"

#include <array>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace duct::app {

static constexpr log::Category kLogCategory{"TriangleRenderPath"};

// Triangle vertex: position + color, 24 bytes stride.
struct TriangleVertex {
    float posX = 0.0F;
    float posY = 0.0F;
    float posZ = 0.0F;
    float r = 0.0F;
    float g = 0.0F;
    float b = 0.0F;
};
static_assert(sizeof(TriangleVertex) == 24);

static constexpr std::array<TriangleVertex, 3> kVertices{{
    {.posX = 0.0F, .posY = -0.5F, .posZ = 0.0F, .r = 1.0F, .g = 0.0F, .b = 0.0F},
    {.posX = 0.5F, .posY = 0.5F, .posZ = 0.0F, .r = 0.0F, .g = 1.0F, .b = 0.0F},
    {.posX = -0.5F, .posY = 0.5F, .posZ = 0.0F, .r = 0.0F, .g = 0.0F, .b = 1.0F},
}};
static constexpr std::uint32_t kVertexCount = static_cast<std::uint32_t>(kVertices.size());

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

struct TriangleRenderPath::Impl {
    rhi::RHIDevice* device = nullptr;
    rhi::ShaderHandle vertShader;
    rhi::ShaderHandle fragShader;
    rhi::PipelineHandle pipelineLayout;
    rhi::PipelineHandle pipeline;
    rhi::BufferHandle vertexBuffer;
    std::uint32_t fbWidth = 0;
    std::uint32_t fbHeight = 0;
    rhi::Format fbFormat = rhi::Format::Undefined;
};

// ── Helpers ─────────────────────────────────────────────────────

static auto LoadShaderModule(rhi::RHIDevice& device, const std::string& shaderDir,
                             const char* filename, rhi::ShaderStage stage, const char* debugName)
    -> Result<rhi::ShaderHandle> {
    std::string path = shaderDir + "/triangle/" + filename;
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

static auto CreateTrianglePipeline(rhi::RHIDevice& device, rhi::ShaderHandle vertShader,
                                   rhi::ShaderHandle fragShader, rhi::PipelineHandle pipelineLayout,
                                   rhi::Format colorFormat) -> Result<rhi::PipelineHandle> {
    rhi::VertexAttributeDesc attrs[]{
        {.location = 0, .format = rhi::VertexFormat::Float32x3, .offset = 0},
        {.location = 1, .format = rhi::VertexFormat::Float32x3, .offset = 12},
    };
    rhi::VertexBufferLayoutDesc vbLayout{
        .binding = 0,
        .stride = 24,
        .attributes = std::span<const rhi::VertexAttributeDesc>(attrs, 2),
    };

    rhi::GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = vertShader;
    pipelineDesc.fragmentShader = fragShader;
    pipelineDesc.pipelineLayout = pipelineLayout;
    pipelineDesc.colorAttachmentFormat = colorFormat;
    pipelineDesc.topology = rhi::PrimitiveTopology::TriangleList;
    pipelineDesc.vertexBuffers = std::span<const rhi::VertexBufferLayoutDesc>(&vbLayout, 1);
    pipelineDesc.debugName = "triangle_pipeline";

    return device.CreateGraphicsPipeline(pipelineDesc);
}

static auto CreateAndUploadVertexBuffer(rhi::RHIDevice& device, gpu::GPUResourceBridge& bridge,
                                        std::span<const std::byte> data)
    -> Result<rhi::BufferHandle> {
    rhi::BufferDesc vbDesc;
    vbDesc.size = data.size();
    vbDesc.usage = rhi::BufferUsage::Vertex;
    vbDesc.memoryUsage = rhi::MemoryUsage::CpuToGpu;
    vbDesc.debugName = "triangle_vb";

    auto vbResult = device.CreateBuffer(vbDesc);
    if (vbResult.IsErr())
        return vbResult;
    auto handle = vbResult.Unwrap();

    gpu::UploadRequest uploadReq;
    uploadReq.dst = handle;
    uploadReq.data = data;
    auto uploadResult = bridge.UploadBuffer(uploadReq);
    if (uploadResult.IsErr()) {
        device.DestroyBuffer(handle);
        return Result<rhi::BufferHandle>::Err(uploadResult.GetError(),
                                              std::string(uploadResult.GetMessage()));
    }
    return Result<rhi::BufferHandle>::Ok(handle);
}

// ── Create ────────────────────────────────────────────────────────

auto TriangleRenderPath::Create(EngineContext& context, const std::string& shaderDir)
    -> Result<std::unique_ptr<TriangleRenderPath>> {
    auto contextResult = ValidateRenderDeviceContext(context);
    if (contextResult.IsErr()) {
        return Result<std::unique_ptr<TriangleRenderPath>>::Err(
            contextResult.GetError(), std::string(contextResult.GetMessage()));
    }

    auto& device = *context.rhiDevice;
    auto& bridge = *context.gpuBridge;
    auto path = std::make_unique<TriangleRenderPath>();
    path->impl_ = std::make_unique<Impl>();
    path->impl_->device = &device;

    // Load shader modules.
    auto vertResult = LoadShaderModule(device, shaderDir, "triangle.vert.spv",
                                       rhi::ShaderStage::Vertex, "triangle_vert");
    if (vertResult.IsErr()) {
        return Result<std::unique_ptr<TriangleRenderPath>>::Err(
            vertResult.GetError(), std::string(vertResult.GetMessage()));
    }
    path->impl_->vertShader = vertResult.Unwrap();

    auto fragResult = LoadShaderModule(device, shaderDir, "triangle.frag.spv",
                                       rhi::ShaderStage::Fragment, "triangle_frag");
    if (fragResult.IsErr()) {
        return Result<std::unique_ptr<TriangleRenderPath>>::Err(
            fragResult.GetError(), std::string(fragResult.GetMessage()));
    }
    path->impl_->fragShader = fragResult.Unwrap();

    // Create pipeline layout.
    rhi::PipelineLayoutDesc layoutDesc;
    layoutDesc.debugName = "triangle_layout";
    auto layoutResult = device.CreatePipelineLayout(layoutDesc);
    if (layoutResult.IsErr()) {
        return Result<std::unique_ptr<TriangleRenderPath>>::Err(
            layoutResult.GetError(), std::string(layoutResult.GetMessage()));
    }
    path->impl_->pipelineLayout = layoutResult.Unwrap();

    // Query swapchain for format and dimensions.
    auto swapchainResult = device.GetSwapchain();
    if (swapchainResult.IsErr()) {
        return Result<std::unique_ptr<TriangleRenderPath>>::Err(
            swapchainResult.GetError(), std::string(swapchainResult.GetMessage()));
    }
    const auto& swapchain = swapchainResult.Unwrap().get();
    path->impl_->fbWidth = swapchain.GetWidth();
    path->impl_->fbHeight = swapchain.GetHeight();
    path->impl_->fbFormat = swapchain.GetFormat();

    // Create graphics pipeline.
    auto pipelineResult =
        CreateTrianglePipeline(device, path->impl_->vertShader, path->impl_->fragShader,
                               path->impl_->pipelineLayout, path->impl_->fbFormat);
    if (pipelineResult.IsErr()) {
        return Result<std::unique_ptr<TriangleRenderPath>>::Err(
            pipelineResult.GetError(), std::string(pipelineResult.GetMessage()));
    }
    path->impl_->pipeline = pipelineResult.Unwrap();

    // Create vertex buffer and upload data.
    auto vbData = std::as_bytes(std::span{kVertices});
    auto vbResult = CreateAndUploadVertexBuffer(device, bridge, vbData);
    if (vbResult.IsErr()) {
        return Result<std::unique_ptr<TriangleRenderPath>>::Err(vbResult.GetError(),
                                                                std::string(vbResult.GetMessage()));
    }
    path->impl_->vertexBuffer = vbResult.Unwrap();

    DUCT_LOG_INFO(kLogCategory, "Triangle render path created (%ux%u, %zu-byte VB)",
                  path->impl_->fbWidth, path->impl_->fbHeight, vbData.size());

    return Result<std::unique_ptr<TriangleRenderPath>>::Ok(std::move(path));
}

TriangleRenderPath::TriangleRenderPath() noexcept = default;

TriangleRenderPath::~TriangleRenderPath() {
    DestroyImpl();
}

void TriangleRenderPath::DestroyImpl() noexcept {
    if (!impl_ || !impl_->device)
        return;

    auto* device = impl_->device;
    device->DestroyBuffer(impl_->vertexBuffer);
    device->DestroyGraphicsPipeline(impl_->pipeline);
    device->DestroyPipelineLayout(impl_->pipelineLayout);
    device->DestroyShaderModule(impl_->fragShader);
    device->DestroyShaderModule(impl_->vertShader);
    impl_->device = nullptr;

    DUCT_LOG_INFO(kLogCategory, "Triangle render path destroyed");
}

// ── BuildFrameGraph ───────────────────────────────────────────────

auto TriangleRenderPath::Name() const noexcept -> std::string_view {
    return "triangle";
}

auto TriangleRenderPath::Tick(EngineContext&) -> Result<void> {
    return Result<void>::Ok();
}

auto TriangleRenderPath::BuildFrameGraph(RenderPathFrameContext& context) -> Result<void> {
    auto& builder = context.frameGraph.GetBuilder();
    if (!context.renderFrameResource.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "TriangleRenderPath requires frame resource context for swapchain declaration");
    }
    const auto backbuffer = builder.ImportBackbuffer(
        "swapchain", frame_graph::FrameGraphTextureDesc{
                         .width = impl_->fbWidth,
                         .height = impl_->fbHeight,
                         .format = impl_->fbFormat,
                         .debugName = "triangle.swapchain",
                         .importedOwnership = frame_graph::ImportedResourceOwnership::Swapchain,
                         .lifetime = frame_graph::FrameResourceLifetime::ImportedCurrentFrame,
                         .outputKind = frame_graph::FrameOutputKind::Swapchain,
                         .outputPolicy = frame_graph::FrameOutputPolicy::DirectPresent,
                         .frameSerial = context.renderFrameResource->frameSerial,
                         .frameSlot = context.renderFrameResource->frameSlot,
                     });
    auto passResult = builder.BeginPass(
        "triangle", frame_graph::PassType::Graphics,
        [this](frame_graph::ExecuteContext& ctx) -> Result<void> {
            auto swapchainResult = ctx.device.GetSwapchain();
            if (swapchainResult.IsErr()) {
                return Result<void>::Err(swapchainResult.GetError(),
                                         "Triangle pass: " +
                                             std::string(swapchainResult.GetMessage()));
            }
            const auto& swapchain = swapchainResult.Unwrap().get();

            const auto renderWidth = swapchain.GetWidth();
            const auto renderHeight = swapchain.GetHeight();

            rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.format = impl_->fbFormat;
            renderingInfo.colorAttachment.clearColor = {0.1f, 0.1f, 0.1f, 1.0f};
            renderingInfo.renderWidth = renderWidth;
            renderingInfo.renderHeight = renderHeight;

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

            auto pipelineSet = ctx.commandList.SetPipeline(impl_->pipeline);
            if (pipelineSet.IsErr())
                return failInPass(pipelineSet);

            rhi::Viewport viewport{
                0.0f, 0.0f, static_cast<float>(renderWidth), static_cast<float>(renderHeight),
                0.0f, 1.0f};
            auto vpSet = ctx.commandList.SetViewport(viewport);
            if (vpSet.IsErr())
                return failInPass(vpSet);

            rhi::ScissorRect scissor{0, 0, renderWidth, renderHeight};
            auto scSet = ctx.commandList.SetScissor(scissor);
            if (scSet.IsErr())
                return failInPass(scSet);

            auto vbSet = ctx.commandList.SetVertexBuffer(impl_->vertexBuffer);
            if (vbSet.IsErr())
                return failInPass(vbSet);

            auto drawResult = ctx.commandList.Draw(kVertexCount);
            if (drawResult.IsErr())
                return failInPass(drawResult);

            return ctx.commandList.EndRendering();
        });
    if (passResult.IsErr()) {
        return passResult;
    }
    return builder.SetColorAttachment(backbuffer, rhi::LoadOp::Clear, rhi::StoreOp::Store);
}

void TriangleRenderPath::OnFramebufferResized(EngineContext&, std::uint32_t,
                                              std::uint32_t) {}

void TriangleRenderPath::Shutdown(EngineContext&) {
    DestroyImpl();
}

} // namespace duct::app
