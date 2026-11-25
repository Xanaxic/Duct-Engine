#include "analytic_grid_overlay.h"

#include "engine/core/error/result_macros.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_shader.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/rendering/shader_system/shader_types.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace duct::render_overlays {

namespace {
constexpr const char* kPassName = "analytic_grid_overlay";
constexpr const char* kPushConstantName = "AnalyticGridPushConstants";
constexpr std::uint32_t kGridVertexCount = 6;

struct alignas(16) AnalyticGridPushConstants {
    math::float4x4 viewProjection = math::float4x4::Identity();
    math::float4 originExtent{};
    math::float4 spacingFadeLine{};
    std::uint32_t packedColors[4]{};
    math::float4 cameraPosition{};
};

static_assert(alignof(AnalyticGridPushConstants) == 16);
static_assert(sizeof(AnalyticGridPushConstants) == 128);

[[nodiscard]] auto IsDefinedColorFormat(rhi::Format format) noexcept -> bool {
    return format != rhi::Format::Undefined && !rhi::IsDepthFormat(format);
}

[[nodiscard]] auto IsFinite(float value) noexcept -> bool {
    return std::isfinite(value);
}

[[nodiscard]] auto IsFinite(AnalyticGridColor value) noexcept -> bool {
    return IsFinite(value.x) && IsFinite(value.y) && IsFinite(value.z) && IsFinite(value.w);
}

[[nodiscard]] auto IsFiniteColor(AnalyticGridColor value) noexcept -> bool {
    return IsFinite(value) && value.x >= 0.0F && value.x <= 1.0F && value.y >= 0.0F &&
           value.y <= 1.0F && value.z >= 0.0F && value.z <= 1.0F && value.w >= 0.0F &&
           value.w <= 1.0F;
}

[[nodiscard]] auto IsFinite(math::float3 value) noexcept -> bool {
    return IsFinite(value.x) && IsFinite(value.y) && IsFinite(value.z);
}

[[nodiscard]] auto IsFinite(const math::float4x4& value) noexcept -> bool {
    for (const auto& row : value.m) {
        for (const float entry : row) {
            if (!IsFinite(entry)) {
                return false;
            }
        }
    }
    return true;
}

[[nodiscard]] auto ClampUnit(float value) noexcept -> float {
    return std::clamp(value, 0.0F, 1.0F);
}

[[nodiscard]] auto PackUnorm8(AnalyticGridColor color) noexcept -> std::uint32_t {
    const auto channel = [](float value) noexcept -> std::uint32_t {
        return static_cast<std::uint32_t>(std::round(ClampUnit(value) * 255.0F));
    };
    return channel(color.x) | (channel(color.y) << 8U) | (channel(color.z) << 16U) |
           (channel(color.w) << 24U);
}

[[nodiscard]] auto FindAnalyticGridPackage(const shader::Library& library, shader::Stage stage,
                                           rhi::Backend backend) -> Result<shader::Package> {
    shader::VariantKey key;
    key.shader = shader::Id{kAnalyticGridShaderId};
    key.variant = kAnalyticGridShaderVariant;
    key.entryPoint = shader::EntryPointId{kAnalyticGridShaderEntryPoint};
    auto package = library.FindVariantStage(key, stage, backend);
    if (package.IsErr()) {
        return duct::PropagateError(std::move(package).TakeError(),
                                    "AnalyticGridOverlayPass shader package");
    }
    return package;
}

[[nodiscard]] auto ValidateAnalyticGridReflection(const shader::Package& package) -> Result<void> {
    if (!package.reflection.resources.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Analytic grid shader must not declare resource bindings",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!package.reflection.vertexInput.attributes.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Analytic grid shader must use procedural vertex input",
                                 duct::ErrorSubsystem::Rendering);
    }
    const auto expectedStages = rhi::ShaderStageMask::Vertex | rhi::ShaderStageMask::Fragment;
    const auto it = std::find_if(package.reflection.pushConstants.begin(),
                                 package.reflection.pushConstants.end(),
                                 [](const shader::PushConstantRange& range) {
                                     return range.name == kPushConstantName && range.offset == 0 &&
                                            range.size == sizeof(AnalyticGridPushConstants);
                                 });
    if (it == package.reflection.pushConstants.end()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Analytic grid shader must declare the Grid push constant range",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (it->stages != expectedStages) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Analytic grid shader Grid push constant range must be vertex+fragment visible",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto MakeShaderModuleDesc(const shader::Package& package, const char* debugName)
    -> Result<rhi::ShaderModuleDesc> {
    auto stage = shader::ToRhiShaderStage(package.stage);
    if (stage.IsErr()) {
        return Result<rhi::ShaderModuleDesc>::Err(std::move(stage).TakeError());
    }
    rhi::ShaderModuleDesc desc;
    desc.format = package.bytecode.format;
    desc.stage = stage.Unwrap();
    desc.bytecode = package.bytecode.bytes;
    desc.entryPoint = package.entryPoint.value.c_str();
    desc.debugName = debugName;
    DUCT_TRY(rhi::Validate(desc));
    return Result<rhi::ShaderModuleDesc>::Ok(desc);
}

[[nodiscard]] auto ValidateOverlayFrameContext(render::OverlayFrameContext& context)
    -> Result<void> {
    auto displayColorResult =
        render::RequireColorBinding(context.displayColor, context.expectedIdentity,
                                    render::ColorDomain::DisplayAcesUnorm, "ViewportColor");
    if (displayColorResult.IsErr()) {
        return Result<void>::Err(std::move(displayColorResult).TakeError());
    }
    auto sceneDepthResult =
        render::RequireDepthBinding(context.sceneDepth, context.expectedIdentity,
                                    render::DepthConvention::ZeroToOneLessCompare, "SceneDepth");
    if (sceneDepthResult.IsErr()) {
        return Result<void>::Err(std::move(sceneDepthResult).TakeError());
    }
    const auto displayColor = std::move(displayColorResult).Unwrap();
    const auto sceneDepth = std::move(sceneDepthResult).Unwrap();
    if (displayColor.texture.extent.width != sceneDepth.texture.extent.width ||
        displayColor.texture.extent.height != sceneDepth.texture.extent.height ||
        displayColor.texture.sampleCount != 1 || sceneDepth.texture.sampleCount != 1) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Analytic grid requires matching single-sample color and depth",
                                 ErrorSubsystem::Rendering);
    }
    if (!IsDefinedColorFormat(displayColor.texture.format)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AnalyticGridOverlayPass: viewport color format is invalid",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!rhi::IsDepthFormat(sceneDepth.texture.format)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AnalyticGridOverlayPass: scene depth format is not a depth "
                                 "format",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsFinite(context.cameraPosition) || !IsFinite(context.viewProjectionMatrix)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "AnalyticGridOverlayPass: camera position or view-projection matrix is not finite",
            duct::ErrorSubsystem::Rendering);
    }

    auto displayColorGraph = render::ValidateGraphTextureBinding(
        context.frameGraph.GetBuilder(), displayColor.texture, "ViewportColor");
    if (displayColorGraph.IsErr()) {
        return displayColorGraph;
    }
    return render::ValidateGraphTextureBinding(context.frameGraph.GetBuilder(), sceneDepth.texture,
                                               "SceneDepth");
}

[[nodiscard]] auto BuildPushConstants(const AnalyticGridConfig& config,
                                      const render::OverlayFrameContext& context)
    -> AnalyticGridPushConstants {
    AnalyticGridPushConstants constants;
    constants.viewProjection = context.viewProjectionMatrix;
    auto origin = context.cameraPosition;
    switch (config.plane) {
    case GridPlane::XZ:
        origin.y = config.planeOffset;
        break;
    case GridPlane::XY:
        origin.z = config.planeOffset;
        break;
    case GridPlane::ZY:
        origin.x = config.planeOffset;
        break;
    }
    constants.originExtent = math::float4{origin.x, origin.y, origin.z, config.halfExtent};
    constants.spacingFadeLine = math::float4{
        config.minorSpacing, config.minorSpacing * static_cast<float>(config.majorLineEvery),
        config.lineWidthPixels, config.fadeStart};
    constants.packedColors[0] = PackUnorm8(config.minorColor);
    constants.packedColors[1] = PackUnorm8(config.majorColor);
    constants.packedColors[2] = PackUnorm8(config.axisUColor);
    constants.packedColors[3] = PackUnorm8(config.axisVColor);
    constants.cameraPosition =
        math::float4{context.cameraPosition.x, context.cameraPosition.y, context.cameraPosition.z,
                     static_cast<float>(config.plane)};
    return constants;
}

} // namespace

auto ValidateAnalyticGridConfig(const AnalyticGridConfig& config) -> Result<void> {
    if (!IsFinite(config.minorSpacing) || config.minorSpacing <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Analytic grid minor spacing must be finite and positive",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (config.majorLineEvery == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Analytic grid major line interval must be positive",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsFinite(config.lineWidthPixels) || config.lineWidthPixels <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Analytic grid line width must be finite and positive",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsFinite(config.planeOffset) ||
        (config.plane != GridPlane::XZ && config.plane != GridPlane::XY &&
         config.plane != GridPlane::ZY)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Analytic grid requires a valid axis plane and finite offset",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsFinite(config.halfExtent) || config.halfExtent <= config.minorSpacing) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Analytic grid half extent must exceed minor spacing",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsFinite(config.fadeStart) || config.fadeStart < 0.0F ||
        config.fadeStart >= config.halfExtent) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Analytic grid fade start must be finite and smaller than half extent",
            duct::ErrorSubsystem::Rendering);
    }
    if (!IsFiniteColor(config.minorColor) || !IsFiniteColor(config.majorColor) ||
        !IsFiniteColor(config.axisUColor) || !IsFiniteColor(config.axisVColor)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Analytic grid colors must be finite normalized RGBA values",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto AnalyticGridPass::Create(const AnalyticGridPassCreateDesc& desc)
    -> Result<std::shared_ptr<AnalyticGridPass>> {
    auto pass = std::shared_ptr<AnalyticGridPass>(new AnalyticGridPass());
    DUCT_TRY(pass->Initialize(desc));
    return Result<std::shared_ptr<AnalyticGridPass>>::Ok(std::move(pass));
}

AnalyticGridPass::~AnalyticGridPass() {
    DestroyResources();
}

auto AnalyticGridPass::SetConfigs(std::span<const AnalyticGridViewConfig> configs) -> Result<void> {
    std::unordered_map<std::string, AnalyticGridConfig> next;
    for (const auto& view : configs) {
        if (!render::IsValid(view.outputId) || next.contains(view.outputId.value)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Analytic grid configurations require unique valid output ids",
                                     duct::ErrorSubsystem::Rendering);
        }
        DUCT_TRY(ValidateAnalyticGridConfig(view.config));
        next.emplace(view.outputId.value, view.config);
    }
    configs_ = std::move(next);
    return Result<void>::Ok();
}

void AnalyticGridPass::Shutdown() noexcept {
    DestroyResources();
    configs_.clear();
    device_ = nullptr;
}

auto AnalyticGridPass::Initialize(const AnalyticGridPassCreateDesc& desc) -> Result<void> {
    if (desc.device == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AnalyticGridOverlayPass requires an RHI device",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.shaderLibrary == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AnalyticGridOverlayPass requires a shader library",
                                 duct::ErrorSubsystem::Rendering);
    }
    const std::uint32_t maxPushBytes = desc.device->GetFeatureProfile().maxPushConstantBytes;
    if (maxPushBytes < sizeof(AnalyticGridPushConstants)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AnalyticGridOverlayPass requires at least " +
                                     std::to_string(sizeof(AnalyticGridPushConstants)) +
                                     " push constant bytes",
                                 duct::ErrorSubsystem::Rendering);
    }

    const rhi::Backend backend = desc.device->GetBackend();
    const rhi::ShaderBytecodeFormat expectedFormat =
        shader::ExpectedBytecodeFormatForBackend(backend);
    if (expectedFormat == rhi::ShaderBytecodeFormat::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AnalyticGridOverlayPass unsupported RHI backend",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto vertexPackage =
        FindAnalyticGridPackage(*desc.shaderLibrary, shader::Stage::Vertex, backend);
    if (vertexPackage.IsErr()) {
        return Result<void>::Err(std::move(vertexPackage).TakeError());
    }
    auto fragmentPackage =
        FindAnalyticGridPackage(*desc.shaderLibrary, shader::Stage::Fragment, backend);
    if (fragmentPackage.IsErr()) {
        return Result<void>::Err(std::move(fragmentPackage).TakeError());
    }
    if (vertexPackage.Unwrap().bytecode.format != expectedFormat ||
        fragmentPackage.Unwrap().bytecode.format != expectedFormat) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "AnalyticGridOverlayPass shader bytecode format does not match RHI backend",
            duct::ErrorSubsystem::Rendering);
    }
    auto vertexReflection = ValidateAnalyticGridReflection(vertexPackage.Unwrap());
    if (vertexReflection.IsErr()) {
        return vertexReflection;
    }
    auto fragmentReflection = ValidateAnalyticGridReflection(fragmentPackage.Unwrap());
    if (fragmentReflection.IsErr()) {
        return fragmentReflection;
    }

    auto vertexDesc = MakeShaderModuleDesc(vertexPackage.Unwrap(), "analytic_grid_overlay_vs");
    if (vertexDesc.IsErr()) {
        return Result<void>::Err(std::move(vertexDesc).TakeError());
    }
    auto fragmentDesc = MakeShaderModuleDesc(fragmentPackage.Unwrap(), "analytic_grid_overlay_fs");
    if (fragmentDesc.IsErr()) {
        return Result<void>::Err(std::move(fragmentDesc).TakeError());
    }

    device_ = desc.device;
    auto vertexShader = device_->CreateShaderModule(vertexDesc.Unwrap());
    if (vertexShader.IsErr()) {
        DestroyResources();
        return Result<void>::Err(std::move(vertexShader).TakeError());
    }
    vertexShader_ = vertexShader.Unwrap();

    auto fragmentShader = device_->CreateShaderModule(fragmentDesc.Unwrap());
    if (fragmentShader.IsErr()) {
        DestroyResources();
        return Result<void>::Err(std::move(fragmentShader).TakeError());
    }
    fragmentShader_ = fragmentShader.Unwrap();

    rhi::PushConstantRange gridRange;
    gridRange.stages = rhi::ShaderStageMask::Vertex | rhi::ShaderStageMask::Fragment;
    gridRange.offset = 0;
    gridRange.size = sizeof(AnalyticGridPushConstants);
    std::array<rhi::PushConstantRange, 1> pushConstants{gridRange};

    rhi::PipelineLayoutDesc layoutDesc;
    layoutDesc.pushConstantRanges = pushConstants;
    layoutDesc.debugName = "analytic_grid_overlay_pipeline_layout";
    auto layout = device_->CreatePipelineLayout(layoutDesc);
    if (layout.IsErr()) {
        DestroyResources();
        return Result<void>::Err(std::move(layout).TakeError());
    }
    pipelineLayout_ = layout.Unwrap();
    return Result<void>::Ok();
}

auto AnalyticGridPass::EnsurePipeline(rhi::Format displayColorFormat, rhi::Format sceneDepthFormat)
    -> Result<void> {
    if (!device_ || !vertexShader_.IsValid() || !fragmentShader_.IsValid() ||
        !pipelineLayout_.IsValid()) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "AnalyticGridOverlayPass resources are not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsDefinedColorFormat(displayColorFormat)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AnalyticGridOverlayPass viewport color format is invalid",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!rhi::IsDepthFormat(sceneDepthFormat)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AnalyticGridOverlayPass scene depth format is invalid",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (pipeline_.IsValid() && pipelineDisplayColorFormat_ == displayColorFormat &&
        pipelineSceneDepthFormat_ == sceneDepthFormat) {
        return Result<void>::Ok();
    }

    DestroyPipeline();

    rhi::GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = vertexShader_;
    pipelineDesc.fragmentShader = fragmentShader_;
    pipelineDesc.pipelineLayout = pipelineLayout_;
    pipelineDesc.colorAttachmentFormat = displayColorFormat;
    pipelineDesc.topology = rhi::PrimitiveTopology::TriangleList;
    pipelineDesc.depthStencil.depthTestEnable = true;
    pipelineDesc.depthStencil.depthWriteEnable = false;
    pipelineDesc.depthStencil.depthCompareOp = rhi::CompareOp::LessOrEqual;
    pipelineDesc.depthStencil.depthAttachmentFormat = sceneDepthFormat;
    pipelineDesc.colorBlend = rhi::ColorBlendState::AlphaBlend();
    pipelineDesc.debugName = "analytic_grid_overlay_pipeline";
    auto pipeline = device_->CreateGraphicsPipeline(pipelineDesc);
    if (pipeline.IsErr()) {
        return Result<void>::Err(std::move(pipeline).TakeError());
    }
    pipeline_ = pipeline.Unwrap();
    pipelineDisplayColorFormat_ = displayColorFormat;
    pipelineSceneDepthFormat_ = sceneDepthFormat;
    return Result<void>::Ok();
}

void AnalyticGridPass::DestroyPipeline() noexcept {
    if (device_ != nullptr && pipeline_.IsValid()) {
        device_->DestroyGraphicsPipeline(pipeline_);
    }
    pipeline_.Reset();
    pipelineDisplayColorFormat_ = rhi::Format::Undefined;
    pipelineSceneDepthFormat_ = rhi::Format::Undefined;
}

void AnalyticGridPass::DestroyResources() noexcept {
    DestroyPipeline();
    if (device_ != nullptr && pipelineLayout_.IsValid()) {
        device_->DestroyPipelineLayout(pipelineLayout_);
    }
    pipelineLayout_.Reset();
    if (device_ != nullptr && fragmentShader_.IsValid()) {
        device_->DestroyShaderModule(fragmentShader_);
    }
    fragmentShader_.Reset();
    if (device_ != nullptr && vertexShader_.IsValid()) {
        device_->DestroyShaderModule(vertexShader_);
    }
    vertexShader_.Reset();
}

auto AnalyticGridPass::Build(render::OverlayFrameContext& context) -> Result<void> {
    const auto found = configs_.find(context.expectedIdentity.outputId.value);
    if (found == configs_.end()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Analytic grid configuration is missing for output " +
                                     context.expectedIdentity.outputId.value,
                                 duct::ErrorSubsystem::Rendering);
    }
    const auto& config = found->second;
    if (!config.visible) {
        return Result<void>::Ok();
    }
    auto contextValidation = ValidateOverlayFrameContext(context);
    if (contextValidation.IsErr()) {
        return contextValidation;
    }
    auto pipeline =
        EnsurePipeline(context.displayColor->texture.format, context.sceneDepth->texture.format);
    if (pipeline.IsErr()) {
        return pipeline;
    }

    const AnalyticGridPushConstants constants = BuildPushConstants(config, context);
    const auto displayColorResource = context.displayColor->texture.resource;
    const auto sceneDepthResource = context.sceneDepth->texture.resource;
    const auto displayColorFormat = context.displayColor->texture.format;
    const auto sceneDepthFormat = context.sceneDepth->texture.format;
    const auto width = context.displayColor->texture.extent.width;
    const auto height = context.displayColor->texture.extent.height;
    auto& builder = context.frameGraph.GetBuilder();
    auto passResult = builder.BeginPass(
        std::string(kPassName) + "/" + context.expectedIdentity.outputId.value,
        frame_graph::PassType::Graphics,
        [this, constants, width, height, displayColorResource, sceneDepthResource,
         displayColorFormat, sceneDepthFormat](frame_graph::ExecuteContext& ctx) -> Result<void> {
            auto displayColorTexture =
                ctx.ResolveTexture(displayColorResource, frame_graph::FrameAccessIntent::Write);
            if (displayColorTexture.IsErr()) {
                return duct::PropagateError(std::move(displayColorTexture).TakeError(),
                                            "Analytic grid viewport color resolve failed");
            }
            auto sceneDepthTexture =
                ctx.ResolveTexture(sceneDepthResource, frame_graph::FrameAccessIntent::Read);
            if (sceneDepthTexture.IsErr()) {
                return duct::PropagateError(std::move(sceneDepthTexture).TakeError(),
                                            "Analytic grid scene depth resolve failed");
            }
            auto colorFinalState = ctx.ResolveAttachmentFinalState(displayColorResource);
            if (colorFinalState.IsErr()) {
                return duct::PropagateError(std::move(colorFinalState).TakeError(),
                                            "Analytic grid color final state resolve failed");
            }

            rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
            renderingInfo.colorAttachment.target.texture = displayColorTexture.Unwrap();
            renderingInfo.colorAttachment.format = displayColorFormat;
            renderingInfo.colorAttachment.loadOp = rhi::LoadOp::Load;
            renderingInfo.colorAttachment.storeOp = rhi::StoreOp::Store;
            renderingInfo.colorAttachment.finalState = colorFinalState.Unwrap();
            renderingInfo.hasDepth = true;
            renderingInfo.depthAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
            renderingInfo.depthAttachment.target.texture = sceneDepthTexture.Unwrap();
            renderingInfo.depthAttachment.format = sceneDepthFormat;
            renderingInfo.depthAttachment.loadOp = rhi::LoadOp::Load;
            renderingInfo.depthAttachment.storeOp = rhi::StoreOp::None;
            renderingInfo.depthAttachment.finalState = rhi::ResourceState::DepthRead;
            renderingInfo.renderWidth = width;
            renderingInfo.renderHeight = height;
            renderingInfo.transitionPolicy = rhi::RenderingTransitionPolicy::External;

            auto begin = ctx.commandList.BeginRendering(renderingInfo);
            if (begin.IsErr()) {
                return begin;
            }
            auto failInPass = [&ctx](Result<void> result) -> Result<void> {
                if (result.IsErr()) {
                    (void)ctx.commandList.EndRendering();
                }
                return result;
            };

            auto setPipeline = ctx.commandList.SetPipeline(pipeline_);
            if (setPipeline.IsErr()) {
                return failInPass(setPipeline);
            }
            auto viewport = ctx.commandList.SetViewport(rhi::Viewport{
                0.0F, 0.0F, static_cast<float>(width), static_cast<float>(height), 0.0F, 1.0F});
            if (viewport.IsErr()) {
                return failInPass(viewport);
            }
            auto scissor = ctx.commandList.SetScissor(rhi::ScissorRect{0, 0, width, height});
            if (scissor.IsErr()) {
                return failInPass(scissor);
            }
            auto constantBytes = std::as_bytes(std::span{&constants, 1});
            auto push = ctx.commandList.PushConstants(
                pipelineLayout_, rhi::ShaderStageMask::Vertex | rhi::ShaderStageMask::Fragment, 0,
                constantBytes);
            if (push.IsErr()) {
                return failInPass(push);
            }
            auto draw = ctx.commandList.Draw(kGridVertexCount);
            if (draw.IsErr()) {
                return failInPass(draw);
            }
            return ctx.commandList.EndRendering();
        },
        {.owner = profiler::Owner::Editor, .displayName = "Grid overlay"});
    if (passResult.IsErr()) {
        return passResult;
    }

    auto color =
        builder.SetColorAttachment(displayColorResource, rhi::LoadOp::Load, rhi::StoreOp::Store);
    if (color.IsErr()) {
        return color;
    }
    return builder.SetDepthReadAttachment(sceneDepthResource, rhi::LoadOp::Load,
                                          rhi::StoreOp::None);
}

} // namespace duct::render_overlays
