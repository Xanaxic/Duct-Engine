#include "box_outline_overlay.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/math/epsilon.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_shader.h"
#include "engine/rendering/shader_system/shader_library.h"

#include <array>
#include <cmath>

namespace duct::render_overlays {
namespace {
constexpr auto kStages = rhi::ShaderStageMask::Vertex | rhi::ShaderStageMask::Fragment;
constexpr std::uint32_t kBoxVertexCount = 12 * 6;

struct alignas(16) BoxOutlinePushConstants {
    math::float4x4 viewProjection;
    math::float4 boundsMin;
    math::float4 boundsMax;
    math::float4 color;
    math::float4 viewport;
};
static_assert(sizeof(BoxOutlinePushConstants) == 128);

struct BoxOutlineDraw {
    BoxOutlinePushConstants constants;
    math::float4 occludedColor;
};

auto IsNormalizedColor(math::float4 color) -> bool {
    return math::IsFinite(color) && color.x >= 0 && color.x <= 1 && color.y >= 0 && color.y <= 1 &&
           color.z >= 0 && color.z <= 1 && color.w >= 0 && color.w <= 1;
}

auto CreateShader(rhi::Device& device, const shader::Library& shaders, shader::Stage stage)
    -> Result<rhi::ShaderHandle> {
    const shader::VariantKey key{.shader = shader::Id{"render_overlay.box_outline"},
                                 .variant = "default",
                                 .entryPoint = shader::EntryPointId{"main"}};
    DUCT_TRY_ASSIGN(auto package, shaders.FindVariantStage(key, stage, device.GetBackend()));
    const auto& ranges = package.reflection.pushConstants;
    if (!package.reflection.resources.empty() ||
        !package.reflection.vertexInput.attributes.empty() || ranges.size() != 1 ||
        ranges.front().name != "BoxOutlinePushConstants" || ranges.front().offset != 0 ||
        ranges.front().size != sizeof(BoxOutlinePushConstants) ||
        ranges.front().stages != kStages ||
        package.bytecode.format != shader::ExpectedBytecodeFormatForBackend(device.GetBackend()))
        return Result<rhi::ShaderHandle>::Err(ErrorCode::InvalidData,
                                              "Box outline shader package has an invalid ABI",
                                              ErrorSubsystem::Rendering);
    DUCT_TRY_ASSIGN(const auto rhiStage, shader::ToRhiShaderStage(stage));
    return device.CreateShaderModule({.format = package.bytecode.format,
                                      .stage = rhiStage,
                                      .bytecode = package.bytecode.bytes,
                                      .entryPoint = package.entryPoint.value.c_str(),
                                      .debugName = "box_outline"});
}
} // namespace

auto BoxOutlinePass::Create(rhi::Device& device, const shader::Library& shaders)
    -> Result<std::shared_ptr<BoxOutlinePass>> {
    auto pass = std::shared_ptr<BoxOutlinePass>(new BoxOutlinePass());
    DUCT_TRY(pass->Initialize(device, shaders));
    return Result<std::shared_ptr<BoxOutlinePass>>::Ok(std::move(pass));
}

BoxOutlinePass::~BoxOutlinePass() {
    Shutdown();
}

auto BoxOutlinePass::Initialize(rhi::Device& device, const shader::Library& shaders)
    -> Result<void> {
    device_ = &device;
    DUCT_TRY_ASSIGN(vertexShader_, CreateShader(device, shaders, shader::Stage::Vertex));
    DUCT_TRY_ASSIGN(fragmentShader_, CreateShader(device, shaders, shader::Stage::Fragment));
    const std::array ranges{rhi::PushConstantRange{
        .stages = kStages, .offset = 0, .size = sizeof(BoxOutlinePushConstants)}};
    DUCT_TRY_ASSIGN(pipelineLayout_,
                    device.CreatePipelineLayout(
                        {.pushConstantRanges = ranges, .debugName = "box_outline_layout"}));
    return Result<void>::Ok();
}

auto BoxOutlinePass::SetConfigs(std::span<const BoxOutlineViewConfig> configs) -> Result<void> {
    std::unordered_map<std::string, std::vector<BoxOutline>> next;
    for (const auto& view : configs) {
        if (!render::IsValid(view.outputId) || next.contains(view.outputId.value))
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Box outlines require unique valid output ids",
                                     ErrorSubsystem::Rendering);
        for (const auto& box : view.boxes) {
            const auto& lo = box.bounds.min;
            const auto& hi = box.bounds.max;
            if (!math::IsFinite(lo) || !math::IsFinite(hi) || lo.x >= hi.x || lo.y >= hi.y ||
                lo.z >= hi.z || !IsNormalizedColor(box.visibleColor) ||
                !IsNormalizedColor(box.occludedColor) || !std::isfinite(box.lineWidthPixels) ||
                box.lineWidthPixels <= 0)
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Box outlines require finite bounds, normalized color "
                                         "and positive pixel width",
                                         ErrorSubsystem::Rendering);
        }
        next.emplace(view.outputId.value, view.boxes);
    }
    configs_ = std::move(next);
    return Result<void>::Ok();
}

auto BoxOutlinePass::EnsurePipeline(rhi::Format color, rhi::Format depth) -> Result<void> {
    if (visiblePipeline_.IsValid() && occludedPipeline_.IsValid() && colorFormat_ == color &&
        depthFormat_ == depth)
        return Result<void>::Ok();
    DestroyPipelines();
    rhi::GraphicsPipelineDesc desc;
    desc.vertexShader = vertexShader_;
    desc.fragmentShader = fragmentShader_;
    desc.pipelineLayout = pipelineLayout_;
    desc.colorAttachmentFormat = color;
    desc.topology = rhi::PrimitiveTopology::TriangleList;
    desc.depthStencil.depthTestEnable = true;
    desc.depthStencil.depthWriteEnable = false;
    desc.depthStencil.depthCompareOp = rhi::CompareOp::LessOrEqual;
    desc.depthStencil.depthAttachmentFormat = depth;
    desc.colorBlend = rhi::ColorBlendState::AlphaBlend();
    desc.debugName = "box_outline_visible";
    DUCT_TRY_ASSIGN(auto visible, device_->CreateGraphicsPipeline(desc));
    desc.depthStencil.depthCompareOp = rhi::CompareOp::Greater;
    desc.debugName = "box_outline_occluded";
    auto occluded = device_->CreateGraphicsPipeline(desc);
    if (occluded.IsErr()) {
        device_->DestroyGraphicsPipeline(visible);
        return Result<void>::Err(std::move(occluded).TakeError());
    }
    visiblePipeline_ = visible;
    occludedPipeline_ = occluded.Unwrap();
    colorFormat_ = color;
    depthFormat_ = depth;
    return Result<void>::Ok();
}

void BoxOutlinePass::DestroyPipelines() noexcept {
    if (device_ != nullptr)
        for (const auto pipeline : {visiblePipeline_, occludedPipeline_})
            if (pipeline.IsValid())
                device_->DestroyGraphicsPipeline(pipeline);
    visiblePipeline_.Reset();
    occludedPipeline_.Reset();
    colorFormat_ = rhi::Format::Undefined;
    depthFormat_ = rhi::Format::Undefined;
}

auto BoxOutlinePass::Build(render::OverlayFrameContext& context, render::OverlayPhase phase)
    -> Result<void> {
    if (phase != render::OverlayPhase::ViewportColorAfterTonemap)
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Box outlines require the post-tonemap phase",
                                 ErrorSubsystem::Rendering);
    const auto found = configs_.find(context.expectedIdentity.outputId.value);
    if (found == configs_.end() || found->second.empty())
        return Result<void>::Ok();
    DUCT_TRY_ASSIGN(const auto color, render::RequireColorBinding(
                                          context.displayColor, context.expectedIdentity,
                                          render::ColorDomain::DisplayAcesUnorm, "ViewportColor"));
    DUCT_TRY_ASSIGN(const auto depth,
                    render::RequireDepthBinding(context.sceneDepth, context.expectedIdentity,
                                                render::DepthConvention::ZeroToOneLessCompare,
                                                "SceneDepth"));
    if (color.texture.extent.width != depth.texture.extent.width ||
        color.texture.extent.height != depth.texture.extent.height ||
        color.texture.sampleCount != 1 || depth.texture.sampleCount != 1)
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Box outlines require matching single-sample color and depth",
                                 ErrorSubsystem::Rendering);
    DUCT_TRY(EnsurePipeline(color.texture.format, depth.texture.format));
    const auto width = color.texture.extent.width;
    const auto height = color.texture.extent.height;
    std::vector<BoxOutlineDraw> draws;
    draws.reserve(found->second.size());
    for (const auto& box : found->second) {
        const auto& lo = box.bounds.min;
        const auto& hi = box.bounds.max;
        draws.push_back({{context.viewProjectionMatrix,
                          {lo.x, lo.y, lo.z, box.lineWidthPixels},
                          {hi.x, hi.y, hi.z, 0},
                          box.visibleColor,
                          {static_cast<float>(width), static_cast<float>(height), 0, 0}},
                         box.occludedColor});
    }
    auto& builder = context.frameGraph.GetBuilder();
    DUCT_TRY(builder.BeginPass(
        "box_outline/" + context.expectedIdentity.outputId.value, frame_graph::PassType::Graphics,
        [this, draws = std::move(draws), color, depth, width,
         height](frame_graph::ExecuteContext& ctx) -> Result<void> {
            DUCT_TRY_ASSIGN(
                const auto colorTexture,
                ctx.ResolveTexture(color.texture.resource, frame_graph::FrameAccessIntent::Write));
            DUCT_TRY_ASSIGN(
                const auto depthTexture,
                ctx.ResolveTexture(depth.texture.resource, frame_graph::FrameAccessIntent::Read));
            DUCT_TRY_ASSIGN(const auto finalState,
                            ctx.ResolveAttachmentFinalState(color.texture.resource));
            rhi::RenderingInfo info;
            info.colorAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
            info.colorAttachment.target.texture = colorTexture;
            info.colorAttachment.format = color.texture.format;
            info.colorAttachment.loadOp = rhi::LoadOp::Load;
            info.colorAttachment.storeOp = rhi::StoreOp::Store;
            info.colorAttachment.finalState = finalState;
            info.hasDepth = true;
            info.depthAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
            info.depthAttachment.target.texture = depthTexture;
            info.depthAttachment.format = depth.texture.format;
            info.depthAttachment.loadOp = rhi::LoadOp::Load;
            info.depthAttachment.storeOp = rhi::StoreOp::None;
            info.depthAttachment.finalState = rhi::ResourceState::DepthRead;
            info.renderWidth = width;
            info.renderHeight = height;
            info.transitionPolicy = rhi::RenderingTransitionPolicy::External;
            DUCT_TRY(ctx.commandList.BeginRendering(info));
            // End the render scope on recording failure as well; preserve both failures.
            auto record = [&]() -> Result<void> {
                DUCT_TRY(ctx.commandList.SetViewport(
                    {0, 0, static_cast<float>(width), static_cast<float>(height), 0, 1}));
                DUCT_TRY(ctx.commandList.SetScissor({0, 0, width, height}));
                for (const bool occluded : {true, false}) {
                    DUCT_TRY(ctx.commandList.SetPipeline(occluded ? occludedPipeline_
                                                                  : visiblePipeline_));
                    for (const auto& draw : draws) {
                        auto constants = draw.constants;
                        if (occluded)
                            constants.color = draw.occludedColor;
                        DUCT_TRY(ctx.commandList.PushConstants(
                            pipelineLayout_, kStages, 0, std::as_bytes(std::span{&constants, 1})));
                        DUCT_TRY(ctx.commandList.Draw(kBoxVertexCount));
                    }
                }
                return Result<void>::Ok();
            }();
            auto end = ctx.commandList.EndRendering();
            if (record.IsErr()) {
                auto error = std::move(record).TakeError();
                if (end.IsErr())
                    error = std::move(error).WithRelated(std::move(end).TakeError());
                return Result<void>::Err(std::move(error));
            }
            return end;
        },
        {.owner = profiler::Owner::Editor, .displayName = "Volume bounds"}));
    DUCT_TRY(
        builder.SetColorAttachment(color.texture.resource, rhi::LoadOp::Load, rhi::StoreOp::Store));
    return builder.SetDepthReadAttachment(depth.texture.resource, rhi::LoadOp::Load,
                                          rhi::StoreOp::None);
}

void BoxOutlinePass::Shutdown() noexcept {
    DestroyPipelines();
    if (device_ != nullptr) {
        if (pipelineLayout_.IsValid())
            device_->DestroyPipelineLayout(pipelineLayout_);
        if (fragmentShader_.IsValid())
            device_->DestroyShaderModule(fragmentShader_);
        if (vertexShader_.IsValid())
            device_->DestroyShaderModule(vertexShader_);
    }
    pipelineLayout_.Reset();
    fragmentShader_.Reset();
    vertexShader_.Reset();
    configs_.clear();
    device_ = nullptr;
}
} // namespace duct::render_overlays
