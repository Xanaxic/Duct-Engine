#include "editor_thumbnail_render_pass.h"

#include "editor-app/app/product/editor_texture_thumbnail.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/shader_system/shader_library.h"

#include <array>

namespace duct::editor {

auto ThumbnailRenderPass::Initialize(rhi::Device& device, const shader::Library& shaders,
                                     std::uint32_t frameSlots, rhi::Format format) -> Result<void> {
    if (pipeline_.IsValid())
        return Result<void>::Ok();
    device_ = &device;
    format_ = format;
    auto initialize = [&]() -> Result<void> {
        const shader::VariantKey key{
            .shader = {"ui.imgui"}, .variant = "default", .entryPoint = {"main"}};
        const auto load = [&](shader::Stage stage) -> Result<rhi::ShaderHandle> {
            DUCT_TRY_ASSIGN(auto package,
                            shaders.FindVariantStage(key, stage, device.GetBackend()));
            DUCT_TRY_ASSIGN(auto rhiStage, shader::ToRhiShaderStage(stage));
            return device.CreateShaderModule({.format = package.bytecode.format,
                                              .stage = rhiStage,
                                              .bytecode = package.bytecode.bytes,
                                              .entryPoint = package.entryPoint.value.c_str(),
                                              .debugName = "editor_thumbnail_sample"});
        };
        DUCT_TRY_ASSIGN(vertex_, load(shader::Stage::Vertex));
        DUCT_TRY_ASSIGN(fragment_, load(shader::Stage::Fragment));
        const std::array entries{
            rhi::BindGroupLayoutEntry{.binding = 0,
                                      .type = rhi::BindingType::CombinedImageSampler,
                                      .stages = rhi::ShaderStageMask::Fragment,
                                      .count = 1}};
        DUCT_TRY_ASSIGN(bindingLayout_,
                        device.CreateBindGroupLayout(
                            {.bindings = entries, .debugName = "editor_thumbnail_sample_binding"}));
        const std::array groups{bindingLayout_};
        const std::array pushes{rhi::PushConstantRange{rhi::ShaderStageMask::Vertex, 0, 16}};
        DUCT_TRY_ASSIGN(
            layout_, device.CreatePipelineLayout({.bindGroupLayouts = groups,
                                                  .pushConstantRanges = pushes,
                                                  .debugName = "editor_thumbnail_sample_layout"}));
        const std::array attributes{rhi::VertexAttributeDesc{0, rhi::VertexFormat::Float32x2, 0},
                                    rhi::VertexAttributeDesc{1, rhi::VertexFormat::Float32x2, 8},
                                    rhi::VertexAttributeDesc{2, rhi::VertexFormat::Float32x4, 16}};
        const std::array buffers{rhi::VertexBufferLayoutDesc{0, 32, attributes}};
        DUCT_TRY_ASSIGN(pipeline_,
                        device.CreateGraphicsPipeline({.vertexShader = vertex_,
                                                       .fragmentShader = fragment_,
                                                       .pipelineLayout = layout_,
                                                       .colorAttachmentFormat = format,
                                                       .vertexBuffers = buffers,
                                                       .debugName = "editor_thumbnail_sample"}));
        DUCT_TRY_ASSIGN(sampler_,
                        device.CreateSampler({.minFilter = rhi::FilterMode::Linear,
                                              .magFilter = rhi::FilterMode::Linear,
                                              .addressU = rhi::AddressMode::ClampToEdge,
                                              .addressV = rhi::AddressMode::ClampToEdge}));
        // Reuse the complete UI sampling shader pair: a white full-screen triangle, no ACES pass.
        constexpr std::array<float, 24> vertices{-1, -1, 0, 0, 1,  1, 1, 1, 3, -1, 2, 0,
                                                 1,  1,  1, 1, -1, 3, 0, 2, 1, 1,  1, 1};
        DUCT_TRY_ASSIGN(vertices_, device.CreateBuffer({.size = sizeof(vertices),
                                                        .usage = rhi::BufferUsage::Vertex,
                                                        .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                                                        .debugName = "editor_thumbnail_triangle"}));
        DUCT_TRY(device.WriteBuffer(vertices_, 0, std::as_bytes(std::span(vertices))));
        for (std::uint32_t slot = 0; slot < frameSlots; ++slot) {
            DUCT_TRY_ASSIGN(auto binding, device.AllocateBindGroup(bindingLayout_));
            bindings_.push_back(binding);
        }
        return Result<void>::Ok();
    }();
    if (initialize.IsErr())
        ShutdownAfterDrain(device.IsDeviceLost());
    return initialize;
}

auto ThumbnailRenderPass::Build(frame_graph::Builder& builder, frame_graph::ResourceHandle input,
                                rhi::TextureHandle inputTexture, frame_graph::ResourceHandle atlas,
                                rhi::FrameResourceContext frame, std::size_t cell, bool& recorded,
                                std::uint32_t targetExtent) -> Result<void> {
    const auto binding = bindings_.at(frame.frameSlot);
    const std::array writes{
        rhi::BindGroupWrite{.bindGroup = binding,
                            .binding = 0,
                            .type = rhi::BindingType::CombinedImageSampler,
                            .image = {.texture = inputTexture, .sampler = sampler_}}};
    DUCT_TRY(device_->UpdateBindGroup(writes));
    const auto columns = targetExtent / kThumbnailExtent;
    const auto x = static_cast<std::uint32_t>(cell % columns) * kThumbnailExtent;
    const auto y = static_cast<std::uint32_t>(cell / columns) * kThumbnailExtent;
    DUCT_TRY(builder.BeginPass(
        "editor_thumbnail_render", frame_graph::PassType::Graphics,
        [this, atlas, binding, x, y, targetExtent,
         &recorded](frame_graph::ExecuteContext& ctx) -> Result<void> {
            DUCT_TRY_ASSIGN(auto destination,
                            ctx.ResolveTexture(atlas, frame_graph::FrameAccessIntent::Write));
            rhi::RenderingInfo rendering;
            rendering.renderWidth = targetExtent;
            rendering.renderHeight = targetExtent;
            rendering.colorAttachment.target = {.kind = rhi::RenderingAttachmentTargetKind::Texture,
                                                .texture = destination};
            rendering.colorAttachment.format = format_;
            rendering.colorAttachment.loadOp = rhi::LoadOp::Load;
            rendering.colorAttachment.storeOp = rhi::StoreOp::Store;
            DUCT_TRY_ASSIGN(rendering.colorAttachment.finalState,
                            ctx.ResolveAttachmentFinalState(atlas));
            rendering.transitionPolicy = rhi::RenderingTransitionPolicy::External;
            DUCT_TRY(ctx.commandList.BeginRendering(rendering));
            auto draw = [&]() -> Result<void> {
                DUCT_TRY(ctx.commandList.SetPipeline(pipeline_));
                DUCT_TRY(ctx.commandList.SetViewport(
                    {float(x), float(y), float(kThumbnailExtent), float(kThumbnailExtent)}));
                DUCT_TRY(ctx.commandList.SetScissor({static_cast<std::int32_t>(x),
                                                     static_cast<std::int32_t>(y), kThumbnailExtent,
                                                     kThumbnailExtent}));
                DUCT_TRY(ctx.commandList.SetVertexBuffer(vertices_));
                DUCT_TRY(ctx.commandList.SetBindGroup(0, layout_, binding));
                constexpr std::array<float, 4> transform{1, 1, 0, 0};
                DUCT_TRY(ctx.commandList.PushConstants(layout_, rhi::ShaderStageMask::Vertex, 0,
                                                       std::as_bytes(std::span(transform))));
                return ctx.commandList.Draw(3, 1, 0, 0);
            }();
            auto ended = ctx.commandList.EndRendering();
            if (draw.IsErr())
                return draw;
            if (ended.IsErr())
                return ended;
            recorded = true;
            return Result<void>::Ok();
        },
        {.owner = profiler::Owner::Editor, .displayName = "Thumbnail render"}));
    DUCT_TRY(builder.Read(input, rhi::ResourceState::ShaderRead,
                          frame_graph::FrameAccessStage::FragmentShader,
                          frame_graph::FrameQueueIntent::Graphics));
    return builder.SetColorAttachment(atlas, rhi::LoadOp::Load, rhi::StoreOp::Store);
}

void ThumbnailRenderPass::ShutdownAfterDrain(bool deviceLost) {
    if (device_ && !deviceLost) {
        for (const auto binding : bindings_)
            device_->FreeBindGroup(binding);
        if (vertices_.IsValid())
            device_->DestroyBuffer(vertices_);
        if (pipeline_.IsValid())
            device_->DestroyGraphicsPipeline(pipeline_);
        if (layout_.IsValid())
            device_->DestroyPipelineLayout(layout_);
        if (bindingLayout_.IsValid())
            device_->DestroyBindGroupLayout(bindingLayout_);
        if (sampler_.IsValid())
            device_->DestroySampler(sampler_);
        if (fragment_.IsValid())
            device_->DestroyShaderModule(fragment_);
        if (vertex_.IsValid())
            device_->DestroyShaderModule(vertex_);
    }
    device_ = nullptr;
    vertex_ = {};
    fragment_ = {};
    bindingLayout_ = {};
    layout_ = {};
    pipeline_ = {};
    sampler_ = {};
    vertices_ = {};
    bindings_.clear();
    format_ = rhi::Format::Undefined;
}

} // namespace duct::editor
