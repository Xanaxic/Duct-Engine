#include "imgui_rhi_renderer.h"

#include "imgui_texture_registry.h"

#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_shader.h"

#include <imgui.h>

#include <array>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <span>
#include <vector>

namespace duct::imgui_backend {

namespace {
constexpr log::Category kLogCategory{"ImGuiRhiRenderer"};

auto ReadFile(const std::string& path) -> Result<std::vector<std::byte>> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::FileNotFound,
                                                   "Failed to open shader: " + path,
                                                   duct::ErrorSubsystem::Rendering);
    }
    const auto size = file.tellg();
    if (size <= 0) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::FileCorrupted,
                                                   "Empty shader file: " + path,
                                                   duct::ErrorSubsystem::Rendering);
    }
    file.seekg(0, std::ios::beg);
    std::vector<std::byte> buffer(static_cast<std::size_t>(size));
    if (!file.read(reinterpret_cast<char*>(buffer.data()), size)) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::FileCorrupted,
                                                   "Failed to read shader: " + path,
                                                   duct::ErrorSubsystem::Rendering);
    }
    return Result<std::vector<std::byte>>::Ok(std::move(buffer));
}

auto LoadShader(rhi::RHIDevice& device, const std::string& shaderDir, const char* filename,
                rhi::ShaderStage stage, const char* debugName) -> Result<rhi::ShaderHandle> {
    const std::string path = shaderDir + "/imgui/" + filename;
    auto spirv = ReadFile(path);
    if (spirv.IsErr()) {
        return Result<rhi::ShaderHandle>::Err(std::move(spirv).TakeError());
    }
    const auto bytes = std::move(spirv).Unwrap();

    rhi::ShaderModuleDesc desc{};
    desc.format = rhi::ShaderBytecodeFormat::Spirv;
    desc.stage = stage;
    desc.bytecode = bytes;
    desc.debugName = debugName;
    return device.CreateShaderModule(desc);
}

} // namespace

ImGuiRhiRenderer::~ImGuiRhiRenderer() {
    Shutdown();
}

void ImGuiRhiRenderer::UnpackColor(std::uint32_t packed, float& r, float& g, float& b,
                                   float& a) noexcept {
    // ImGui IM_COL32 packs as 0xAABBGGRR (R in the low byte).
    constexpr float kInv = 1.0f / 255.0f;
    r = static_cast<float>(packed & 0xFFu) * kInv;
    g = static_cast<float>((packed >> 8) & 0xFFu) * kInv;
    b = static_cast<float>((packed >> 16) & 0xFFu) * kInv;
    a = static_cast<float>((packed >> 24) & 0xFFu) * kInv;
}

auto ImGuiRhiRenderer::Initialize(rhi::RHIDevice& device, ImGuiTextureRegistry& registry,
                                  const std::string& shaderDir, rhi::Format colorFormat,
                                  std::uint32_t framesInFlight) -> Result<void> {
    if (device_ != nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState, "ImGuiRhiRenderer already initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (framesInFlight == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "framesInFlight must be >= 1",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!registry.GetBindGroupLayout().IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ImGuiRhiRenderer: registry has no bind group layout",
                                 duct::ErrorSubsystem::Editor);
    }

    // Shaders.
    auto vert =
        LoadShader(device, shaderDir, "imgui.vert.spv", rhi::ShaderStage::Vertex, "imgui_vert");
    if (vert.IsErr()) {
        return Result<void>::Err(std::move(vert).TakeError());
    }
    auto frag =
        LoadShader(device, shaderDir, "imgui.frag.spv", rhi::ShaderStage::Fragment, "imgui_frag");
    if (frag.IsErr()) {
        device.DestroyShaderModule(vert.Unwrap());
        return Result<void>::Err(std::move(frag).TakeError());
    }
    vertShader_ = vert.Unwrap();
    fragShader_ = frag.Unwrap();

    // Pipeline layout: group 0 = combined image sampler, push constants for scale+translate.
    rhi::PushConstantRange pushRange{};
    pushRange.stages = rhi::ShaderStageMask::Vertex;
    pushRange.offset = 0;
    pushRange.size = sizeof(PushConstantBlock);

    const rhi::BindGroupLayoutHandle bindGroupLayout = registry.GetBindGroupLayout();
    rhi::PipelineLayoutDesc layoutDesc{};
    layoutDesc.bindGroupLayouts = std::span<const rhi::BindGroupLayoutHandle>(&bindGroupLayout, 1);
    layoutDesc.pushConstantRanges = std::span<const rhi::PushConstantRange>(&pushRange, 1);
    layoutDesc.debugName = "imgui_pipeline_layout";

    auto layoutResult = device.CreatePipelineLayout(layoutDesc);
    if (layoutResult.IsErr()) {
        device.DestroyShaderModule(fragShader_);
        device.DestroyShaderModule(vertShader_);
        return Result<void>::Err(std::move(layoutResult).TakeError());
    }
    pipelineLayout_ = layoutResult.Unwrap();

    // Vertex layout: pos (Float32x2) @0, uv (Float32x2) @8, col (Float32x4) @16.
    const std::array<rhi::VertexAttributeDesc, 3> attrs{{
        {.location = 0, .format = rhi::VertexFormat::Float32x2, .offset = 0},
        {.location = 1, .format = rhi::VertexFormat::Float32x2, .offset = 8},
        {.location = 2, .format = rhi::VertexFormat::Float32x4, .offset = 16},
    }};
    rhi::VertexBufferLayoutDesc vbLayout{};
    vbLayout.binding = 0;
    vbLayout.stride = kVertexStride;
    vbLayout.attributes = attrs;

    rhi::GraphicsPipelineDesc pipelineDesc{};
    pipelineDesc.vertexShader = vertShader_;
    pipelineDesc.fragmentShader = fragShader_;
    pipelineDesc.pipelineLayout = pipelineLayout_;
    pipelineDesc.colorAttachmentFormat = colorFormat;
    pipelineDesc.topology = rhi::PrimitiveTopology::TriangleList;
    pipelineDesc.vertexBuffers = std::span<const rhi::VertexBufferLayoutDesc>(&vbLayout, 1);
    pipelineDesc.colorBlend = rhi::ColorBlendState::AlphaBlend(); // ImGui needs alpha blending.
    pipelineDesc.debugName = "imgui_pipeline";

    auto pipelineResult = device.CreateGraphicsPipeline(pipelineDesc);
    if (pipelineResult.IsErr()) {
        device.DestroyPipelineLayout(pipelineLayout_);
        device.DestroyShaderModule(fragShader_);
        device.DestroyShaderModule(vertShader_);
        return Result<void>::Err(std::move(pipelineResult).TakeError());
    }
    pipeline_ = pipelineResult.Unwrap();

    device_ = &device;
    registry_ = &registry;
    framesInFlight_ = framesInFlight;
    frames_.assign(framesInFlight, FrameBuffers{});

    DUCT_LOG_INFO(kLogCategory, "ImGui RHI renderer initialized (%u frame slots)", framesInFlight);
    return Result<void>::Ok();
}

auto ImGuiRhiRenderer::EnsureBuffers(std::uint32_t frameSlot, std::uint64_t vertexBytes,
                                     std::uint64_t indexBytes) -> Result<void> {
    auto& frame = frames_[frameSlot];

    if (vertexBytes > frame.vertexCapacityBytes) {
        // Grow with headroom to avoid recreating every frame.
        const std::uint64_t newCapacity = vertexBytes + (vertexBytes / 2) + kVertexStride;
        rhi::BufferDesc desc{};
        desc.size = newCapacity;
        desc.usage = rhi::BufferUsage::Vertex;
        desc.memoryUsage = rhi::MemoryUsage::CpuToGpu;
        desc.debugName = "imgui_vertex_buffer";
        auto result = device_->CreateBuffer(desc);
        if (result.IsErr()) {
            return Result<void>::Err(std::move(result).TakeError());
        }
        // Replace only this (current, safe) slot's buffer.
        if (frame.vertexBuffer.IsValid()) {
            device_->DestroyBuffer(frame.vertexBuffer);
        }
        frame.vertexBuffer = result.Unwrap();
        frame.vertexCapacityBytes = newCapacity;
    }

    if (indexBytes > frame.indexCapacityBytes) {
        const std::uint64_t newCapacity = indexBytes + (indexBytes / 2) + sizeof(std::uint32_t);
        rhi::BufferDesc desc{};
        desc.size = newCapacity;
        desc.usage = rhi::BufferUsage::Index;
        desc.memoryUsage = rhi::MemoryUsage::CpuToGpu;
        desc.debugName = "imgui_index_buffer";
        auto result = device_->CreateBuffer(desc);
        if (result.IsErr()) {
            return Result<void>::Err(std::move(result).TakeError());
        }
        if (frame.indexBuffer.IsValid()) {
            device_->DestroyBuffer(frame.indexBuffer);
        }
        frame.indexBuffer = result.Unwrap();
        frame.indexCapacityBytes = newCapacity;
    }

    return Result<void>::Ok();
}

auto ImGuiRhiRenderer::Render(rhi::RHICommandList& commandList, const ImDrawData* drawData,
                              std::uint32_t frameSlot, std::uint64_t renderFrameSerial)
    -> Result<void> {
    if (device_ == nullptr) {
        return Result<void>::Err(ErrorCode::NotInitialized, "ImGuiRhiRenderer not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (frameSlot >= framesInFlight_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Render: frameSlot out of range",
                                 duct::ErrorSubsystem::Editor);
    }
    if (renderFrameSerial == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Render: renderFrameSerial must be non-zero",
                                 duct::ErrorSubsystem::Editor);
    }
    if (drawData == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "Render: null draw data",
                                 duct::ErrorSubsystem::Editor);
    }

    // Nothing to draw (e.g. fully clipped or empty frame) is not an error.
    if (drawData->CmdListsCount <= 0 || drawData->TotalVtxCount <= 0) {
        return Result<void>::Ok();
    }

    const auto totalVtx = static_cast<std::size_t>(drawData->TotalVtxCount);
    const auto totalIdx = static_cast<std::size_t>(drawData->TotalIdxCount);

    // ── CPU repack: interleaved ImDrawVert -> RHI Vertex; ImDrawIdx -> uint32 ──
    vertexScratch_.clear();
    indexScratch_.clear();
    vertexScratch_.reserve(totalVtx);
    indexScratch_.reserve(totalIdx);

    // Per-cmd-list base offsets into the merged buffers, so we can apply
    // VtxOffset/IdxOffset while keeping a single bound vertex/index buffer.
    struct DrawEntry {
        UiTextureHandle texture;
        rhi::ScissorRect scissor;
        std::uint32_t indexCount;
        std::uint32_t firstIndex;
        std::int32_t vertexOffset;
    };
    std::vector<DrawEntry> draws;

    const ImVec2 clipOff = drawData->DisplayPos;
    const ImVec2 clipScale = drawData->FramebufferScale;
    const float fbWidth = drawData->DisplaySize.x * clipScale.x;
    const float fbHeight = drawData->DisplaySize.y * clipScale.y;
    if (!(fbWidth > 0.0f) || !(fbHeight > 0.0f)) {
        return Result<void>::Ok();
    }

    for (int n = 0; n < drawData->CmdListsCount; ++n) {
        const ImDrawList* cmdList = drawData->CmdLists[n];
        const auto vertexBase = static_cast<std::int32_t>(vertexScratch_.size());
        const auto indexBase = static_cast<std::uint32_t>(indexScratch_.size());

        for (int v = 0; v < cmdList->VtxBuffer.Size; ++v) {
            const ImDrawVert& src = cmdList->VtxBuffer.Data[v];
            Vertex out{};
            out.posX = src.pos.x;
            out.posY = src.pos.y;
            out.u = src.uv.x;
            out.v = src.uv.y;
            UnpackColor(src.col, out.r, out.g, out.b, out.a);
            vertexScratch_.push_back(out);
        }
        for (int i = 0; i < cmdList->IdxBuffer.Size; ++i) {
            indexScratch_.push_back(static_cast<std::uint32_t>(cmdList->IdxBuffer.Data[i]));
        }

        for (int c = 0; c < cmdList->CmdBuffer.Size; ++c) {
            const ImDrawCmd& cmd = cmdList->CmdBuffer.Data[c];
            if (cmd.UserCallback != nullptr) {
                // We do not support user callbacks in v0; skipping silently would
                // hide content, so treat it as an explicit error.
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "ImGui user draw callbacks are not supported in v0",
                                         duct::ErrorSubsystem::Editor);
            }
            if (cmd.ElemCount == 0) {
                continue;
            }

            // Clip rect -> framebuffer pixels.
            float clipMinX = (cmd.ClipRect.x - clipOff.x) * clipScale.x;
            float clipMinY = (cmd.ClipRect.y - clipOff.y) * clipScale.y;
            float clipMaxX = (cmd.ClipRect.z - clipOff.x) * clipScale.x;
            float clipMaxY = (cmd.ClipRect.w - clipOff.y) * clipScale.y;
            if (clipMinX < 0.0f) {
                clipMinX = 0.0f;
            }
            if (clipMinY < 0.0f) {
                clipMinY = 0.0f;
            }
            if (clipMaxX > fbWidth) {
                clipMaxX = fbWidth;
            }
            if (clipMaxY > fbHeight) {
                clipMaxY = fbHeight;
            }
            if (clipMaxX <= clipMinX || clipMaxY <= clipMinY) {
                continue;
            }

            DrawEntry entry{};
            entry.texture = UiTextureHandle::Unpack(static_cast<std::uint64_t>(cmd.GetTexID()));
            entry.scissor.x = static_cast<std::int32_t>(clipMinX);
            entry.scissor.y = static_cast<std::int32_t>(clipMinY);
            entry.scissor.width = static_cast<std::uint32_t>(clipMaxX - clipMinX);
            entry.scissor.height = static_cast<std::uint32_t>(clipMaxY - clipMinY);
            entry.indexCount = cmd.ElemCount;
            entry.firstIndex = indexBase + cmd.IdxOffset;
            entry.vertexOffset = vertexBase + static_cast<std::int32_t>(cmd.VtxOffset);
            draws.push_back(entry);
        }
    }

    if (draws.empty()) {
        return Result<void>::Ok();
    }

    // ── Upload to the current slot's buffers ──
    const std::uint64_t vertexBytes = vertexScratch_.size() * sizeof(Vertex);
    const std::uint64_t indexBytes = indexScratch_.size() * sizeof(std::uint32_t);
    auto ensure = EnsureBuffers(frameSlot, vertexBytes, indexBytes);
    if (ensure.IsErr()) {
        return ensure;
    }
    auto& frame = frames_[frameSlot];

    {
        std::span<const std::byte> vtxSpan(
            reinterpret_cast<const std::byte*>(vertexScratch_.data()), vertexBytes);
        auto w = device_->WriteBuffer(frame.vertexBuffer, 0, vtxSpan);
        if (w.IsErr()) {
            return w;
        }
        std::span<const std::byte> idxSpan(reinterpret_cast<const std::byte*>(indexScratch_.data()),
                                           indexBytes);
        auto w2 = device_->WriteBuffer(frame.indexBuffer, 0, idxSpan);
        if (w2.IsErr()) {
            return w2;
        }
    }

    // ── Record draw commands ──
    auto pipelineSet = commandList.SetPipeline(pipeline_);
    if (pipelineSet.IsErr()) {
        return pipelineSet;
    }

    rhi::Viewport viewport{0.0f, 0.0f, fbWidth, fbHeight, 0.0f, 1.0f};
    auto vpSet = commandList.SetViewport(viewport);
    if (vpSet.IsErr()) {
        return vpSet;
    }

    auto vbSet = commandList.SetVertexBuffer(frame.vertexBuffer);
    if (vbSet.IsErr()) {
        return vbSet;
    }
    auto ibSet = commandList.SetIndexBuffer(frame.indexBuffer);
    if (ibSet.IsErr()) {
        return ibSet;
    }

    // Push constants: scale = 2/size, translate = -1 - origin*scale (Y-down NDC).
    PushConstantBlock pc{};
    pc.scaleX = 2.0f / drawData->DisplaySize.x;
    pc.scaleY = 2.0f / drawData->DisplaySize.y;
    pc.translateX = -1.0f - drawData->DisplayPos.x * pc.scaleX;
    pc.translateY = -1.0f - drawData->DisplayPos.y * pc.scaleY;
    {
        std::span<const std::byte> pcSpan(reinterpret_cast<const std::byte*>(&pc), sizeof(pc));
        auto push =
            commandList.PushConstants(pipelineLayout_, rhi::ShaderStageMask::Vertex, 0, pcSpan);
        if (push.IsErr()) {
            return push;
        }
    }

    for (const auto& draw : draws) {
        auto descResult = registry_->ResolveForFrame(draw.texture, frameSlot, renderFrameSerial);
        if (descResult.IsErr()) {
            // Stale id / generation mismatch — explicit error, no silent skip.
            return Result<void>::Err(std::move(descResult).TakeError());
        }
        auto bind = commandList.SetBindGroup(0, pipelineLayout_, descResult.Unwrap());
        if (bind.IsErr()) {
            return bind;
        }
        auto scissorSet = commandList.SetScissor(draw.scissor);
        if (scissorSet.IsErr()) {
            return scissorSet;
        }
        auto drawResult =
            commandList.DrawIndexed(draw.indexCount, 1, draw.firstIndex, draw.vertexOffset, 0);
        if (drawResult.IsErr()) {
            return drawResult;
        }
    }

    return Result<void>::Ok();
}

void ImGuiRhiRenderer::Shutdown() noexcept {
    if (device_ == nullptr) {
        return;
    }
    for (auto& frame : frames_) {
        if (frame.vertexBuffer.IsValid()) {
            device_->DestroyBuffer(frame.vertexBuffer);
        }
        if (frame.indexBuffer.IsValid()) {
            device_->DestroyBuffer(frame.indexBuffer);
        }
    }
    frames_.clear();
    if (pipeline_.IsValid()) {
        device_->DestroyGraphicsPipeline(pipeline_);
        pipeline_.Reset();
    }
    if (pipelineLayout_.IsValid()) {
        device_->DestroyPipelineLayout(pipelineLayout_);
        pipelineLayout_.Reset();
    }
    if (fragShader_.IsValid()) {
        device_->DestroyShaderModule(fragShader_);
        fragShader_.Reset();
    }
    if (vertShader_.IsValid()) {
        device_->DestroyShaderModule(vertShader_);
        vertShader_.Reset();
    }
    registry_ = nullptr;
    framesInFlight_ = 0;
    device_ = nullptr;
}

} // namespace duct::imgui_backend
