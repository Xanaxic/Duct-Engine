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
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/rendering/shader_system/shader_types.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <span>
#include <string_view>
#include <vector>

namespace duct::imgui_backend {

namespace {
constexpr log::Category kLogCategory{"ImGuiRhiRenderer"};
constexpr std::string_view kImGuiShaderId = "ui.imgui";
constexpr std::string_view kImGuiShaderVariant = "default";
constexpr std::string_view kImGuiShaderEntryPoint = "main";
constexpr std::string_view kTransformPushConstant = "Transform";

[[nodiscard]] auto FindImGuiShaderPackage(const shader::ShaderLibrary& library,
                                          shader::ShaderStage stage, rhi::Backend backend)
    -> Result<shader::ShaderPackage> {
    shader::ShaderVariantKey key;
    key.shader = shader::ShaderId{std::string{kImGuiShaderId}};
    key.variant = kImGuiShaderVariant;
    key.entryPoint = shader::ShaderEntryPointId{std::string{kImGuiShaderEntryPoint}};
    auto package = library.FindVariantStage(key, stage, backend);
    if (package.IsErr()) {
        return duct::PropagateError(std::move(package).TakeError(),
                                    "ImGui renderer shader package");
    }
    return package;
}

[[nodiscard]] auto ValidateImGuiVertexPackage(const shader::ShaderPackage& package)
    -> Result<void> {
    if (!package.reflection.resources.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ImGui vertex shader must not declare resource bindings",
                                 duct::ErrorSubsystem::Rendering);
    }
    const auto& vertexInput = package.reflection.vertexInput;
    const std::array<shader::ShaderVertexAttribute, 3> expectedAttributes{{
        {.semantic = "POSITION",
         .location = 0,
         .format = rhi::VertexFormat::Float32x2,
         .offset = 0},
        {.semantic = "TEXCOORD0",
         .location = 1,
         .format = rhi::VertexFormat::Float32x2,
         .offset = 8},
        {.semantic = "COLOR0", .location = 2, .format = rhi::VertexFormat::Float32x4, .offset = 16},
    }};
    if (vertexInput.binding != 0 || vertexInput.stride != ImGuiRhiRenderer::kVertexStride ||
        vertexInput.attributes.size() != expectedAttributes.size() ||
        !std::equal(vertexInput.attributes.begin(), vertexInput.attributes.end(),
                    expectedAttributes.begin())) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ImGui vertex shader package has an incompatible vertex layout",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (package.reflection.pushConstants.size() != 1) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ImGui vertex shader package must declare one Transform push constant range",
            duct::ErrorSubsystem::Rendering);
    }
    const shader::ShaderPushConstantRange& push = package.reflection.pushConstants.front();
    if (push.name != kTransformPushConstant || push.stages != rhi::ShaderStageMask::Vertex ||
        push.offset != 0 || push.size != sizeof(ImGuiRhiRenderer::PushConstantBlock)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ImGui vertex shader Transform push constant contract is incompatible",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateImGuiFragmentPackage(const shader::ShaderPackage& package)
    -> Result<void> {
    if (!package.reflection.vertexInput.attributes.empty() ||
        !package.reflection.pushConstants.empty() || package.reflection.resources.size() != 1) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ImGui fragment shader package has an incompatible reflection shape",
            duct::ErrorSubsystem::Rendering);
    }
    const shader::ShaderResourceBinding& texture = package.reflection.resources.front();
    if (texture.group.value != "UiTexture" || texture.name != "Texture" || texture.slot != 0 ||
        texture.type != rhi::BindingType::CombinedImageSampler ||
        texture.stages != rhi::ShaderStageMask::Fragment || texture.count != 1) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ImGui fragment shader texture binding contract is incompatible",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto CreateShaderModule(rhi::RHIDevice& device, const shader::ShaderPackage& package,
                                      const char* debugName) -> Result<rhi::ShaderHandle> {
    auto packageValidation = shader::ValidatePackageForBackend(package, device.GetBackend());
    if (packageValidation.IsErr()) {
        return Result<rhi::ShaderHandle>::Err(std::move(packageValidation).TakeError());
    }
    auto stage = shader::ToRhiShaderStage(package.stage);
    if (stage.IsErr()) {
        return Result<rhi::ShaderHandle>::Err(std::move(stage).TakeError());
    }
    rhi::ShaderModuleDesc desc{};
    desc.format = package.bytecode.format;
    desc.stage = stage.Unwrap();
    desc.bytecode = package.bytecode.bytes;
    desc.entryPoint = package.entryPoint.value.c_str();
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

    auto shaderLibrary = shader::ShaderLibrary::LoadFromPackageRoot(shaderDir);
    if (shaderLibrary.IsErr()) {
        return duct::PropagateError(std::move(shaderLibrary).TakeError(),
                                    "ImGuiRhiRenderer::Initialize shader library");
    }
    auto vertexPackage = FindImGuiShaderPackage(shaderLibrary.Unwrap(), shader::ShaderStage::Vertex,
                                                device.GetBackend());
    if (vertexPackage.IsErr()) {
        return Result<void>::Err(std::move(vertexPackage).TakeError());
    }
    auto fragmentPackage = FindImGuiShaderPackage(
        shaderLibrary.Unwrap(), shader::ShaderStage::Fragment, device.GetBackend());
    if (fragmentPackage.IsErr()) {
        return Result<void>::Err(std::move(fragmentPackage).TakeError());
    }
    auto vertexContract = ValidateImGuiVertexPackage(vertexPackage.Unwrap());
    if (vertexContract.IsErr()) {
        return vertexContract;
    }
    auto fragmentContract = ValidateImGuiFragmentPackage(fragmentPackage.Unwrap());
    if (fragmentContract.IsErr()) {
        return fragmentContract;
    }
    auto vertexShader = CreateShaderModule(device, vertexPackage.Unwrap(), "imgui_vert");
    if (vertexShader.IsErr()) {
        return Result<void>::Err(std::move(vertexShader).TakeError());
    }
    auto fragmentShader = CreateShaderModule(device, fragmentPackage.Unwrap(), "imgui_frag");
    if (fragmentShader.IsErr()) {
        device.DestroyShaderModule(vertexShader.Unwrap());
        return Result<void>::Err(std::move(fragmentShader).TakeError());
    }
    vertShader_ = vertexShader.Unwrap();
    fragShader_ = fragmentShader.Unwrap();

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
    primaryColorFormat_ = colorFormat;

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
            deferredBuffers_.push_back(frame.vertexBuffer);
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
            deferredBuffers_.push_back(frame.indexBuffer);
        }
        frame.indexBuffer = result.Unwrap();
        frame.indexCapacityBytes = newCapacity;
    }

    return Result<void>::Ok();
}

auto ImGuiRhiRenderer::EnsurePipeline(rhi::Format colorFormat) -> Result<rhi::PipelineHandle> {
    if (device_ == nullptr || !pipelineLayout_.IsValid()) {
        return Result<rhi::PipelineHandle>::Err(ErrorCode::NotInitialized,
                                                "ImGui renderer pipeline owner is not initialized",
                                                duct::ErrorSubsystem::Editor);
    }
    if (colorFormat == rhi::Format::Undefined) {
        return Result<rhi::PipelineHandle>::Err(ErrorCode::InvalidData,
                                                "ImGui viewport color format is Undefined",
                                                duct::ErrorSubsystem::Editor);
    }
    if (colorFormat == primaryColorFormat_) {
        return Result<rhi::PipelineHandle>::Ok(pipeline_);
    }
    for (const auto& record : additionalPipelines_) {
        if (record.format == colorFormat) {
            return Result<rhi::PipelineHandle>::Ok(record.pipeline);
        }
    }

    const std::array<rhi::VertexAttributeDesc, 3> attributes{{
        {.location = 0, .format = rhi::VertexFormat::Float32x2, .offset = 0},
        {.location = 1, .format = rhi::VertexFormat::Float32x2, .offset = 8},
        {.location = 2, .format = rhi::VertexFormat::Float32x4, .offset = 16},
    }};
    rhi::VertexBufferLayoutDesc vertexLayout{};
    vertexLayout.binding = 0;
    vertexLayout.stride = kVertexStride;
    vertexLayout.attributes = attributes;

    rhi::GraphicsPipelineDesc desc{};
    desc.vertexShader = vertShader_;
    desc.fragmentShader = fragShader_;
    desc.pipelineLayout = pipelineLayout_;
    desc.colorAttachmentFormat = colorFormat;
    desc.topology = rhi::PrimitiveTopology::TriangleList;
    desc.vertexBuffers = std::span<const rhi::VertexBufferLayoutDesc>(&vertexLayout, 1);
    desc.colorBlend = rhi::ColorBlendState::AlphaBlend();
    desc.debugName = "imgui_viewport_pipeline";
    auto created = device_->CreateGraphicsPipeline(desc);
    if (created.IsErr()) {
        return Result<rhi::PipelineHandle>::Err(std::move(created).TakeError());
    }
    additionalPipelines_.push_back(PipelineRecord{
        .format = colorFormat,
        .pipeline = created.Unwrap(),
    });
    return Result<rhi::PipelineHandle>::Ok(created.Unwrap());
}

auto ImGuiRhiRenderer::Render(rhi::RHICommandList& commandList, const ImDrawData* drawData,
                              std::uint32_t frameSlot, std::uint64_t renderFrameSerial)
    -> Result<void> {
    if (device_ == nullptr) {
        return Result<void>::Err(ErrorCode::NotInitialized, "ImGuiRhiRenderer not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (preparedBatch_.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Render cannot run while a viewport batch is prepared",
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

auto ImGuiRhiRenderer::PrepareBatch(std::span<const ViewportDrawData> viewports,
                                    std::uint32_t frameSlot, std::uint64_t renderFrameSerial)
    -> Result<PreparedBatchToken> {
    if (device_ == nullptr) {
        return Result<PreparedBatchToken>::Err(ErrorCode::NotInitialized,
                                               "ImGuiRhiRenderer not initialized",
                                               duct::ErrorSubsystem::Editor);
    }
    if (preparedBatch_.IsValid()) {
        return Result<PreparedBatchToken>::Err(ErrorCode::InvalidState,
                                               "An ImGui viewport batch is already prepared",
                                               duct::ErrorSubsystem::Editor);
    }
    if (viewports.empty() || frameSlot >= framesInFlight_ || renderFrameSerial == 0) {
        return Result<PreparedBatchToken>::Err(
            ErrorCode::InvalidData,
            "PrepareBatch requires viewports, a valid frame slot and non-zero frame serial",
            duct::ErrorSubsystem::Editor);
    }

    std::size_t totalVertices = 0;
    std::size_t totalIndices = 0;
    for (const auto& viewport : viewports) {
        if (viewport.drawData == nullptr) {
            return Result<PreparedBatchToken>::Err(ErrorCode::InvalidData,
                                                   "PrepareBatch received null draw data",
                                                   duct::ErrorSubsystem::Editor);
        }
        auto pipeline = EnsurePipeline(viewport.colorFormat);
        if (pipeline.IsErr()) {
            return Result<PreparedBatchToken>::Err(std::move(pipeline).TakeError());
        }
        if (viewport.drawData->TotalVtxCount < 0 || viewport.drawData->TotalIdxCount < 0) {
            return Result<PreparedBatchToken>::Err(ErrorCode::InvalidData,
                                                   "ImGui draw totals are negative",
                                                   duct::ErrorSubsystem::Editor);
        }
        totalVertices += static_cast<std::size_t>(viewport.drawData->TotalVtxCount);
        totalIndices += static_cast<std::size_t>(viewport.drawData->TotalIdxCount);
    }

    vertexScratch_.clear();
    indexScratch_.clear();
    preparedDraws_.clear();
    preparedViewports_.clear();
    vertexScratch_.reserve(totalVertices);
    indexScratch_.reserve(totalIndices);
    preparedViewports_.reserve(viewports.size());

    for (const auto& viewport : viewports) {
        const ImDrawData& drawData = *viewport.drawData;
        const ImVec2 clipOffset = drawData.DisplayPos;
        const ImVec2 clipScale = drawData.FramebufferScale;
        const float framebufferWidth = drawData.DisplaySize.x * clipScale.x;
        const float framebufferHeight = drawData.DisplaySize.y * clipScale.y;
        PreparedViewport prepared{
            .colorFormat = viewport.colorFormat,
            .displayPosX = drawData.DisplayPos.x,
            .displayPosY = drawData.DisplayPos.y,
            .displayWidth = drawData.DisplaySize.x,
            .displayHeight = drawData.DisplaySize.y,
            .framebufferWidth = framebufferWidth,
            .framebufferHeight = framebufferHeight,
            .firstDraw = preparedDraws_.size(),
        };

        if (framebufferWidth > 0.0F && framebufferHeight > 0.0F) {
            for (int listIndex = 0; listIndex < drawData.CmdListsCount; ++listIndex) {
                const ImDrawList* commandList = drawData.CmdLists[listIndex];
                const auto vertexBase = static_cast<std::int32_t>(vertexScratch_.size());
                const auto indexBase = static_cast<std::uint32_t>(indexScratch_.size());

                for (int vertexIndex = 0; vertexIndex < commandList->VtxBuffer.Size;
                     ++vertexIndex) {
                    const ImDrawVert& source = commandList->VtxBuffer.Data[vertexIndex];
                    Vertex destination{};
                    destination.posX = source.pos.x;
                    destination.posY = source.pos.y;
                    destination.u = source.uv.x;
                    destination.v = source.uv.y;
                    UnpackColor(source.col, destination.r, destination.g, destination.b,
                                destination.a);
                    vertexScratch_.push_back(destination);
                }
                for (int index = 0; index < commandList->IdxBuffer.Size; ++index) {
                    indexScratch_.push_back(
                        static_cast<std::uint32_t>(commandList->IdxBuffer.Data[index]));
                }

                for (int commandIndex = 0; commandIndex < commandList->CmdBuffer.Size;
                     ++commandIndex) {
                    const ImDrawCmd& command = commandList->CmdBuffer.Data[commandIndex];
                    if (command.UserCallback != nullptr) {
                        preparedDraws_.clear();
                        preparedViewports_.clear();
                        return Result<PreparedBatchToken>::Err(
                            ErrorCode::InvalidData,
                            "ImGui user draw callbacks are not supported in viewport batches",
                            duct::ErrorSubsystem::Editor);
                    }
                    if (command.ElemCount == 0) {
                        continue;
                    }

                    float clipMinX = (command.ClipRect.x - clipOffset.x) * clipScale.x;
                    float clipMinY = (command.ClipRect.y - clipOffset.y) * clipScale.y;
                    float clipMaxX = (command.ClipRect.z - clipOffset.x) * clipScale.x;
                    float clipMaxY = (command.ClipRect.w - clipOffset.y) * clipScale.y;
                    clipMinX = (std::max)(clipMinX, 0.0F);
                    clipMinY = (std::max)(clipMinY, 0.0F);
                    clipMaxX = (std::min)(clipMaxX, framebufferWidth);
                    clipMaxY = (std::min)(clipMaxY, framebufferHeight);
                    if (clipMaxX <= clipMinX || clipMaxY <= clipMinY) {
                        continue;
                    }

                    preparedDraws_.push_back(DrawEntry{
                        .texture =
                            UiTextureHandle::Unpack(static_cast<std::uint64_t>(command.GetTexID())),
                        .scissor =
                            rhi::ScissorRect{
                                .x = static_cast<std::int32_t>(clipMinX),
                                .y = static_cast<std::int32_t>(clipMinY),
                                .width = static_cast<std::uint32_t>(clipMaxX - clipMinX),
                                .height = static_cast<std::uint32_t>(clipMaxY - clipMinY),
                            },
                        .indexCount = command.ElemCount,
                        .firstIndex = indexBase + command.IdxOffset,
                        .vertexOffset = vertexBase + static_cast<std::int32_t>(command.VtxOffset),
                    });
                }
            }
        }
        prepared.drawCount = preparedDraws_.size() - prepared.firstDraw;
        preparedViewports_.push_back(prepared);
    }

    if (!vertexScratch_.empty() || !indexScratch_.empty()) {
        if (vertexScratch_.empty() || indexScratch_.empty()) {
            preparedDraws_.clear();
            preparedViewports_.clear();
            return Result<PreparedBatchToken>::Err(
                ErrorCode::InvalidData,
                "ImGui viewport batch has vertices without indices or indices without vertices",
                duct::ErrorSubsystem::Editor);
        }
        const std::uint64_t vertexBytes = vertexScratch_.size() * sizeof(Vertex);
        const std::uint64_t indexBytes = indexScratch_.size() * sizeof(std::uint32_t);
        auto buffers = EnsureBuffers(frameSlot, vertexBytes, indexBytes);
        if (buffers.IsErr()) {
            preparedDraws_.clear();
            preparedViewports_.clear();
            return Result<PreparedBatchToken>::Err(std::move(buffers).TakeError());
        }
        auto& frame = frames_[frameSlot];
        auto vertexWrite = device_->WriteBuffer(
            frame.vertexBuffer, 0,
            std::span<const std::byte>(reinterpret_cast<const std::byte*>(vertexScratch_.data()),
                                       vertexBytes));
        if (vertexWrite.IsErr()) {
            preparedDraws_.clear();
            preparedViewports_.clear();
            return Result<PreparedBatchToken>::Err(std::move(vertexWrite).TakeError());
        }
        auto indexWrite = device_->WriteBuffer(
            frame.indexBuffer, 0,
            std::span<const std::byte>(reinterpret_cast<const std::byte*>(indexScratch_.data()),
                                       indexBytes));
        if (indexWrite.IsErr()) {
            preparedDraws_.clear();
            preparedViewports_.clear();
            return Result<PreparedBatchToken>::Err(std::move(indexWrite).TakeError());
        }
    }

    if (nextPreparedBatchSerial_ == 0) {
        nextPreparedBatchSerial_ = 1;
    }
    preparedBatch_ = PreparedBatchToken{nextPreparedBatchSerial_++};
    preparedFrameSlot_ = frameSlot;
    preparedRenderFrameSerial_ = renderFrameSerial;
    return Result<PreparedBatchToken>::Ok(preparedBatch_);
}

auto ImGuiRhiRenderer::RenderPreparedViewport(rhi::RHICommandList& commandList,
                                              PreparedBatchToken token, std::size_t viewportIndex)
    -> Result<void> {
    if (!token.IsValid() || token != preparedBatch_ || viewportIndex >= preparedViewports_.size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderPreparedViewport received a stale token or index",
                                 duct::ErrorSubsystem::Editor);
    }
    const PreparedViewport& viewport = preparedViewports_[viewportIndex];
    if (viewport.drawCount == 0) {
        return Result<void>::Ok();
    }
    auto pipeline = EnsurePipeline(viewport.colorFormat);
    if (pipeline.IsErr()) {
        return Result<void>::Err(std::move(pipeline).TakeError());
    }
    auto& frame = frames_[preparedFrameSlot_];
    auto pipelineSet = commandList.SetPipeline(pipeline.Unwrap());
    if (pipelineSet.IsErr()) {
        return pipelineSet;
    }
    auto viewportSet = commandList.SetViewport(rhi::Viewport{
        0.0F, 0.0F, viewport.framebufferWidth, viewport.framebufferHeight, 0.0F, 1.0F});
    if (viewportSet.IsErr()) {
        return viewportSet;
    }
    auto vertexSet = commandList.SetVertexBuffer(frame.vertexBuffer);
    if (vertexSet.IsErr()) {
        return vertexSet;
    }
    auto indexSet = commandList.SetIndexBuffer(frame.indexBuffer);
    if (indexSet.IsErr()) {
        return indexSet;
    }

    PushConstantBlock constants{};
    constants.scaleX = 2.0F / viewport.displayWidth;
    constants.scaleY = 2.0F / viewport.displayHeight;
    constants.translateX = -1.0F - viewport.displayPosX * constants.scaleX;
    constants.translateY = -1.0F - viewport.displayPosY * constants.scaleY;
    auto push = commandList.PushConstants(
        pipelineLayout_, rhi::ShaderStageMask::Vertex, 0,
        std::span<const std::byte>(reinterpret_cast<const std::byte*>(&constants),
                                   sizeof(constants)));
    if (push.IsErr()) {
        return push;
    }

    const std::size_t drawEnd = viewport.firstDraw + viewport.drawCount;
    for (std::size_t index = viewport.firstDraw; index < drawEnd; ++index) {
        const DrawEntry& draw = preparedDraws_[index];
        auto descriptor = registry_->ResolveForFrame(draw.texture, preparedFrameSlot_,
                                                     preparedRenderFrameSerial_);
        if (descriptor.IsErr()) {
            return Result<void>::Err(std::move(descriptor).TakeError());
        }
        auto bind = commandList.SetBindGroup(0, pipelineLayout_, descriptor.Unwrap());
        if (bind.IsErr()) {
            return bind;
        }
        auto scissor = commandList.SetScissor(draw.scissor);
        if (scissor.IsErr()) {
            return scissor;
        }
        auto drawResult =
            commandList.DrawIndexed(draw.indexCount, 1, draw.firstIndex, draw.vertexOffset, 0);
        if (drawResult.IsErr()) {
            return drawResult;
        }
    }
    return Result<void>::Ok();
}

auto ImGuiRhiRenderer::FinishPreparedBatch(PreparedBatchToken token) -> Result<void> {
    if (!token.IsValid() || token != preparedBatch_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FinishPreparedBatch received a stale token",
                                 duct::ErrorSubsystem::Editor);
    }
    preparedBatch_ = {};
    preparedFrameSlot_ = 0;
    preparedRenderFrameSerial_ = 0;
    preparedDraws_.clear();
    preparedViewports_.clear();
    return Result<void>::Ok();
}

void ImGuiRhiRenderer::CollectDeferredBuffersAtSafePoint() noexcept {
    if (device_ == nullptr) {
        deferredBuffers_.clear();
        return;
    }
    for (const auto buffer : deferredBuffers_) {
        if (buffer.IsValid()) {
            device_->DestroyBuffer(buffer);
        }
    }
    deferredBuffers_.clear();
}

void ImGuiRhiRenderer::Shutdown() noexcept {
    if (device_ == nullptr) {
        return;
    }
    CollectDeferredBuffersAtSafePoint();
    for (auto& frame : frames_) {
        if (frame.vertexBuffer.IsValid()) {
            device_->DestroyBuffer(frame.vertexBuffer);
        }
        if (frame.indexBuffer.IsValid()) {
            device_->DestroyBuffer(frame.indexBuffer);
        }
    }
    frames_.clear();
    for (auto& record : additionalPipelines_) {
        if (record.pipeline.IsValid()) {
            device_->DestroyGraphicsPipeline(record.pipeline);
        }
    }
    additionalPipelines_.clear();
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
    primaryColorFormat_ = rhi::Format::Undefined;
    preparedDraws_.clear();
    preparedViewports_.clear();
    preparedBatch_ = {};
    preparedFrameSlot_ = 0;
    preparedRenderFrameSerial_ = 0;
    nextPreparedBatchSerial_ = 1;
    device_ = nullptr;
}

} // namespace duct::imgui_backend
