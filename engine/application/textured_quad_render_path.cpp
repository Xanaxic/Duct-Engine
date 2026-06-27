#include "textured_quad_render_path.h"

#include "engine/core/log/log.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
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

static constexpr log::Category kLogCategory{"TexturedQuadRenderPath"};

// ── Vertex data ─────────────────────────────────────────────────────

// Quad vertex: position + UV, 16 bytes stride.
struct QuadVertex {
    float posX = 0.0F;
    float posY = 0.0F;
    float u = 0.0F;
    float v = 0.0F;
};
static_assert(sizeof(QuadVertex) == 16);

// Fullscreen quad in Vulkan NDC (Y-down).
static constexpr std::array<QuadVertex, 6> kQuadVertices{{
    // pos(x,y)     uv(u,v)
    {.posX = -1.0F, .posY = 1.0F, .u = 0.0F, .v = 0.0F},  // top-left
    {.posX = 1.0F, .posY = 1.0F, .u = 1.0F, .v = 0.0F},   // top-right
    {.posX = 1.0F, .posY = -1.0F, .u = 1.0F, .v = 1.0F},  // bottom-right
    {.posX = -1.0F, .posY = 1.0F, .u = 0.0F, .v = 0.0F},  // top-left
    {.posX = 1.0F, .posY = -1.0F, .u = 1.0F, .v = 1.0F},  // bottom-right
    {.posX = -1.0F, .posY = -1.0F, .u = 0.0F, .v = 1.0F}, // bottom-left
}};
static constexpr std::uint32_t kQuadVertexCount = static_cast<std::uint32_t>(kQuadVertices.size());

// ── Checkerboard texture data ───────────────────────────────────────

static constexpr std::uint32_t kCheckerTexWidth = 4;
static constexpr std::uint32_t kCheckerTexHeight = 4;

static auto MakeCheckerboardData()
    -> std::array<std::byte, kCheckerTexWidth * kCheckerTexHeight * 4> {
    std::array<std::byte, kCheckerTexWidth * kCheckerTexHeight * 4> data{};
    for (std::uint32_t y = 0; y < kCheckerTexHeight; ++y) {
        for (std::uint32_t x = 0; x < kCheckerTexWidth; ++x) {
            const bool isWhite = ((x / 2) + (y / 2)) % 2 == 0;
            const std::uint32_t idx = (y * kCheckerTexWidth + x) * 4;
            data[idx + 0] = static_cast<std::byte>(255);               // R
            data[idx + 1] = static_cast<std::byte>(isWhite ? 255 : 0); // G
            data[idx + 2] = static_cast<std::byte>(isWhite ? 255 : 0); // B
            data[idx + 3] = static_cast<std::byte>(255);               // A
        }
    }
    return data;
}

// ── Helpers ─────────────────────────────────────────────────────────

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
    std::string path = shaderDir + "/textured_quad/" + filename;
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

static auto CreateTextureAndUpload(rhi::RHIDevice& device, gpu::GPUResourceBridge& bridge)
    -> Result<rhi::TextureHandle> {
    rhi::TextureDesc texDesc{};
    texDesc.width = kCheckerTexWidth;
    texDesc.height = kCheckerTexHeight;
    texDesc.format = rhi::Format::R8G8B8A8_UNorm;
    texDesc.dimension = rhi::TextureDimension::Texture2D;
    texDesc.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
    texDesc.debugName = "CheckerTexture";

    auto texResult = device.CreateTexture(texDesc);
    if (texResult.IsErr())
        return texResult;

    auto handle = texResult.Unwrap();

    auto checkerData = MakeCheckerboardData();
    gpu::TextureUploadRequest uploadReq{};
    uploadReq.dst = handle;
    uploadReq.width = kCheckerTexWidth;
    uploadReq.height = kCheckerTexHeight;
    uploadReq.format = rhi::Format::R8G8B8A8_UNorm;
    uploadReq.data = checkerData;

    auto uploadResult = bridge.UploadTexture2D(uploadReq);
    if (uploadResult.IsErr()) {
        device.DestroyTexture(handle);
        return Result<rhi::TextureHandle>::Err(uploadResult.GetError(),
                                               std::string(uploadResult.GetMessage()));
    }

    return Result<rhi::TextureHandle>::Ok(handle);
}

static auto CreateSampler(rhi::RHIDevice& device) -> Result<rhi::SamplerHandle> {
    rhi::SamplerDesc samplerDesc{};
    samplerDesc.minFilter = rhi::FilterMode::Nearest;
    samplerDesc.magFilter = rhi::FilterMode::Nearest;
    samplerDesc.addressU = rhi::AddressMode::Repeat;
    samplerDesc.addressV = rhi::AddressMode::Repeat;
    samplerDesc.debugName = "CheckerSampler";
    return device.CreateSampler(samplerDesc);
}

static auto CreateBindGroupLayout(rhi::RHIDevice& device) -> Result<rhi::BindGroupLayoutHandle> {
    rhi::BindGroupLayoutEntry binding{};
    binding.binding = 0;
    binding.type = rhi::BindingType::CombinedImageSampler;
    binding.stages = rhi::ShaderStageMask::Fragment;
    binding.count = 1;

    rhi::BindGroupLayoutDesc layoutDesc{};
    layoutDesc.bindings = std::span<const rhi::BindGroupLayoutEntry>(&binding, 1);
    layoutDesc.debugName = "TexturedQuadLayout";

    return device.CreateBindGroupLayout(layoutDesc);
}

static auto AllocateAndUpdateBindGroup(rhi::RHIDevice& device, rhi::BindGroupLayoutHandle layout,
                                       rhi::TextureHandle texture, rhi::SamplerHandle sampler)
    -> Result<rhi::BindGroupHandle> {
    auto bindGroupResult = device.AllocateBindGroup(layout);
    if (bindGroupResult.IsErr())
        return bindGroupResult;
    auto bindGroup = bindGroupResult.Unwrap();

    rhi::BindGroupWrite write{};
    write.bindGroup = bindGroup;
    write.binding = 0;
    write.type = rhi::BindingType::CombinedImageSampler;
    write.image.texture = texture;
    write.image.sampler = sampler;

    std::array<rhi::BindGroupWrite, 1> writes{write};
    auto updateResult = device.UpdateBindGroup(writes);
    if (updateResult.IsErr()) {
        device.FreeBindGroup(bindGroup);
        return Result<rhi::BindGroupHandle>::Err(updateResult.GetError(),
                                                 std::string(updateResult.GetMessage()));
    }

    return Result<rhi::BindGroupHandle>::Ok(bindGroup);
}

static auto CreateTexturedQuadPipeline(rhi::RHIDevice& device, rhi::ShaderHandle vertShader,
                                       rhi::ShaderHandle fragShader,
                                       rhi::PipelineHandle pipelineLayout, rhi::Format colorFormat)
    -> Result<rhi::PipelineHandle> {
    rhi::VertexAttributeDesc attrs[]{
        {.location = 0, .format = rhi::VertexFormat::Float32x2, .offset = 0},
        {.location = 1, .format = rhi::VertexFormat::Float32x2, .offset = 8},
    };
    rhi::VertexBufferLayoutDesc vbLayout{
        .binding = 0,
        .stride = 16,
        .attributes = std::span<const rhi::VertexAttributeDesc>(attrs, 2),
    };

    rhi::GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = vertShader;
    pipelineDesc.fragmentShader = fragShader;
    pipelineDesc.pipelineLayout = pipelineLayout;
    pipelineDesc.colorAttachmentFormat = colorFormat;
    pipelineDesc.topology = rhi::PrimitiveTopology::TriangleList;
    pipelineDesc.vertexBuffers = std::span<const rhi::VertexBufferLayoutDesc>(&vbLayout, 1);
    pipelineDesc.debugName = "textured_quad_pipeline";

    return device.CreateGraphicsPipeline(pipelineDesc);
}

static auto CreateAndUploadVertexBuffer(rhi::RHIDevice& device, gpu::GPUResourceBridge& bridge,
                                        std::span<const std::byte> data)
    -> Result<rhi::BufferHandle> {
    rhi::BufferDesc vbDesc;
    vbDesc.size = data.size();
    vbDesc.usage = rhi::BufferUsage::Vertex;
    vbDesc.memoryUsage = rhi::MemoryUsage::CpuToGpu;
    vbDesc.debugName = "textured_quad_vb";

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

// ── Impl ────────────────────────────────────────────────────────────

struct TexturedQuadRenderPath::Impl {
    rhi::RHIDevice* device = nullptr;
    rhi::ShaderHandle vertShader;
    rhi::ShaderHandle fragShader;
    rhi::BindGroupLayoutHandle bindGroupLayout;
    rhi::BindGroupHandle bindGroup;
    rhi::PipelineHandle pipelineLayout;
    rhi::PipelineHandle pipeline;
    rhi::TextureHandle texture;
    rhi::SamplerHandle sampler;
    rhi::BufferHandle vertexBuffer;
    std::uint32_t fbWidth = 0;
    std::uint32_t fbHeight = 0;
    rhi::Format fbFormat = rhi::Format::Undefined;
};

// ── Create ──────────────────────────────────────────────────────────

auto TexturedQuadRenderPath::Create(EngineContext& context, const std::string& shaderDir)
    -> Result<std::unique_ptr<TexturedQuadRenderPath>> {
    auto contextResult = ValidateRenderDeviceContext(context);
    if (contextResult.IsErr()) {
        return Result<std::unique_ptr<TexturedQuadRenderPath>>::Err(
            contextResult.GetError(), std::string(contextResult.GetMessage()));
    }

    auto& device = *context.rhiDevice;
    auto& bridge = *context.gpuBridge;
    auto path = std::make_unique<TexturedQuadRenderPath>();
    path->impl_ = std::make_unique<Impl>();
    path->impl_->device = &device;

    // Load shader modules.
    auto vertResult = LoadShaderModule(device, shaderDir, "textured_quad.vert.spv",
                                       rhi::ShaderStage::Vertex, "textured_quad_vert");
    if (vertResult.IsErr()) {
        return Result<std::unique_ptr<TexturedQuadRenderPath>>::Err(
            vertResult.GetError(), std::string(vertResult.GetMessage()));
    }
    path->impl_->vertShader = vertResult.Unwrap();

    auto fragResult = LoadShaderModule(device, shaderDir, "textured_quad.frag.spv",
                                       rhi::ShaderStage::Fragment, "textured_quad_frag");
    if (fragResult.IsErr()) {
        return Result<std::unique_ptr<TexturedQuadRenderPath>>::Err(
            fragResult.GetError(), std::string(fragResult.GetMessage()));
    }
    path->impl_->fragShader = fragResult.Unwrap();

    // Create checkerboard texture.
    auto texResult = CreateTextureAndUpload(device, bridge);
    if (texResult.IsErr()) {
        return Result<std::unique_ptr<TexturedQuadRenderPath>>::Err(
            texResult.GetError(), std::string(texResult.GetMessage()));
    }
    path->impl_->texture = texResult.Unwrap();

    // Create sampler.
    auto samplerResult = CreateSampler(device);
    if (samplerResult.IsErr()) {
        return Result<std::unique_ptr<TexturedQuadRenderPath>>::Err(
            samplerResult.GetError(), std::string(samplerResult.GetMessage()));
    }
    path->impl_->sampler = samplerResult.Unwrap();

    // Create bind group layout.
    auto bindGroupLayoutResult = CreateBindGroupLayout(device);
    if (bindGroupLayoutResult.IsErr()) {
        return Result<std::unique_ptr<TexturedQuadRenderPath>>::Err(
            bindGroupLayoutResult.GetError(), std::string(bindGroupLayoutResult.GetMessage()));
    }
    path->impl_->bindGroupLayout = bindGroupLayoutResult.Unwrap();

    // Allocate and update bind group.
    auto bindGroupResult = AllocateAndUpdateBindGroup(device, path->impl_->bindGroupLayout,
                                                      path->impl_->texture, path->impl_->sampler);
    if (bindGroupResult.IsErr()) {
        return Result<std::unique_ptr<TexturedQuadRenderPath>>::Err(
            bindGroupResult.GetError(), std::string(bindGroupResult.GetMessage()));
    }
    path->impl_->bindGroup = bindGroupResult.Unwrap();

    // Create pipeline layout with bind group layout.
    rhi::PipelineLayoutDesc layoutDesc;
    layoutDesc.bindGroupLayouts =
        std::span<const rhi::BindGroupLayoutHandle>(&path->impl_->bindGroupLayout, 1);
    layoutDesc.debugName = "textured_quad_layout";
    auto layoutResult = device.CreatePipelineLayout(layoutDesc);
    if (layoutResult.IsErr()) {
        return Result<std::unique_ptr<TexturedQuadRenderPath>>::Err(
            layoutResult.GetError(), std::string(layoutResult.GetMessage()));
    }
    path->impl_->pipelineLayout = layoutResult.Unwrap();

    // Query swapchain for format and dimensions.
    auto swapchainResult = device.GetSwapchain();
    if (swapchainResult.IsErr()) {
        return Result<std::unique_ptr<TexturedQuadRenderPath>>::Err(
            swapchainResult.GetError(), std::string(swapchainResult.GetMessage()));
    }
    const auto& swapchain = swapchainResult.Unwrap().get();
    path->impl_->fbWidth = swapchain.GetWidth();
    path->impl_->fbHeight = swapchain.GetHeight();
    path->impl_->fbFormat = swapchain.GetFormat();

    // Create graphics pipeline.
    auto pipelineResult =
        CreateTexturedQuadPipeline(device, path->impl_->vertShader, path->impl_->fragShader,
                                   path->impl_->pipelineLayout, path->impl_->fbFormat);
    if (pipelineResult.IsErr()) {
        return Result<std::unique_ptr<TexturedQuadRenderPath>>::Err(
            pipelineResult.GetError(), std::string(pipelineResult.GetMessage()));
    }
    path->impl_->pipeline = pipelineResult.Unwrap();

    // Create vertex buffer and upload data.
    auto vbData = std::as_bytes(std::span{kQuadVertices});
    auto vbResult = CreateAndUploadVertexBuffer(device, bridge, vbData);
    if (vbResult.IsErr()) {
        return Result<std::unique_ptr<TexturedQuadRenderPath>>::Err(
            vbResult.GetError(), std::string(vbResult.GetMessage()));
    }
    path->impl_->vertexBuffer = vbResult.Unwrap();

    DUCT_LOG_INFO(kLogCategory,
                  "Textured quad render path created (%ux%u, %zux%zu tex, %zu-byte VB)",
                  path->impl_->fbWidth, path->impl_->fbHeight, kCheckerTexWidth, kCheckerTexHeight,
                  vbData.size());

    return Result<std::unique_ptr<TexturedQuadRenderPath>>::Ok(std::move(path));
}

TexturedQuadRenderPath::TexturedQuadRenderPath() noexcept = default;

TexturedQuadRenderPath::~TexturedQuadRenderPath() {
    DestroyImpl();
}

void TexturedQuadRenderPath::DestroyImpl() noexcept {
    if (!impl_ || !impl_->device)
        return;

    auto* device = impl_->device;
    device->DestroyBuffer(impl_->vertexBuffer);
    device->DestroyGraphicsPipeline(impl_->pipeline);
    device->DestroyPipelineLayout(impl_->pipelineLayout);
    device->FreeBindGroup(impl_->bindGroup);
    device->DestroyBindGroupLayout(impl_->bindGroupLayout);
    device->DestroySampler(impl_->sampler);
    device->DestroyTexture(impl_->texture);
    device->DestroyShaderModule(impl_->fragShader);
    device->DestroyShaderModule(impl_->vertShader);
    impl_->device = nullptr;

    DUCT_LOG_INFO(kLogCategory, "Textured quad render path destroyed");
}

// ── BuildFrameGraph ─────────────────────────────────────────────────

auto TexturedQuadRenderPath::Name() const noexcept -> std::string_view {
    return "textured_quad";
}

auto TexturedQuadRenderPath::Tick(EngineContext&) -> Result<void> {
    return Result<void>::Ok();
}

auto TexturedQuadRenderPath::BuildFrameGraph(RenderPathFrameContext& context) -> Result<void> {
    auto& builder = context.frameGraph.GetBuilder();
    if (!context.renderFrameResource.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "TexturedQuadRenderPath requires frame resource context for swapchain declaration");
    }
    const auto backbuffer = builder.ImportBackbuffer(
        "swapchain", frame_graph::FrameGraphTextureDesc{
                         .width = impl_->fbWidth,
                         .height = impl_->fbHeight,
                         .format = impl_->fbFormat,
                         .debugName = "textured_quad.swapchain",
                         .importedOwnership = frame_graph::ImportedResourceOwnership::Swapchain,
                         .lifetime = frame_graph::FrameResourceLifetime::ImportedCurrentFrame,
                         .outputKind = frame_graph::FrameOutputKind::Swapchain,
                         .outputPolicy = frame_graph::FrameOutputPolicy::DirectPresent,
                         .frameSerial = context.renderFrameResource->frameSerial,
                         .frameSlot = context.renderFrameResource->frameSlot,
                     });
    auto passResult = builder.BeginPass(
        "textured_quad", frame_graph::PassType::Graphics,
        [this](frame_graph::ExecuteContext& ctx) -> Result<void> {
            auto swapchainResult = ctx.device.GetSwapchain();
            if (swapchainResult.IsErr()) {
                return Result<void>::Err(swapchainResult.GetError(),
                                         "Textured quad pass: " +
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

            auto bindDescriptorResult =
                ctx.commandList.SetBindGroup(0, impl_->pipelineLayout, impl_->bindGroup);
            if (bindDescriptorResult.IsErr())
                return failInPass(bindDescriptorResult);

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

            auto drawResult = ctx.commandList.Draw(kQuadVertexCount);
            if (drawResult.IsErr())
                return failInPass(drawResult);

            return ctx.commandList.EndRendering();
        });
    if (passResult.IsErr()) {
        return passResult;
    }
    return builder.SetColorAttachment(backbuffer, rhi::LoadOp::Clear, rhi::StoreOp::Store);
}

void TexturedQuadRenderPath::OnFramebufferResized(EngineContext&, std::uint32_t, std::uint32_t) {}

void TexturedQuadRenderPath::Shutdown(EngineContext&) {
    DestroyImpl();
}

} // namespace duct::app
