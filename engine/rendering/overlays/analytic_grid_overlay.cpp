#include "analytic_grid_overlay.h"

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
constexpr const char* kPushConstantName = "Grid";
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

[[nodiscard]] auto IsFinite(AnalyticGridOverlayColor value) noexcept -> bool {
    return IsFinite(value.x) && IsFinite(value.y) && IsFinite(value.z) && IsFinite(value.w);
}

[[nodiscard]] auto IsFiniteColor(AnalyticGridOverlayColor value) noexcept -> bool {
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

[[nodiscard]] auto PackUnorm8(AnalyticGridOverlayColor color) noexcept -> std::uint32_t {
    const auto channel = [](float value) noexcept -> std::uint32_t {
        return static_cast<std::uint32_t>(std::round(ClampUnit(value) * 255.0F));
    };
    return channel(color.x) | (channel(color.y) << 8U) | (channel(color.z) << 16U) |
           (channel(color.w) << 24U);
}

[[nodiscard]] auto ExpectedShaderFormatForBackend(rhi::Backend backend) noexcept
    -> rhi::ShaderBytecodeFormat {
    switch (backend) {
    case rhi::Backend::Vulkan:
        return rhi::ShaderBytecodeFormat::Spirv;
    case rhi::Backend::D3D12:
        return rhi::ShaderBytecodeFormat::Dxil;
    }
    return rhi::ShaderBytecodeFormat::Undefined;
}

[[nodiscard]] auto FindAnalyticGridPackage(const shader::ShaderLibrary& library,
                                           shader::ShaderStage stage, rhi::Backend backend)
    -> Result<shader::ShaderPackage> {
    shader::ShaderVariantKey key;
    key.shader = shader::ShaderId{kAnalyticGridShaderId};
    key.variant = kAnalyticGridShaderVariant;
    key.entryPoint = shader::ShaderEntryPointId{kAnalyticGridShaderEntryPoint};
    auto package = library.FindVariantStage(key, stage, backend);
    if (package.IsErr()) {
        return duct::PropagateError(std::move(package).TakeError(),
                                    "AnalyticGridOverlayPass shader package");
    }
    return package;
}

[[nodiscard]] auto ValidateAnalyticGridReflection(const shader::ShaderPackage& package)
    -> Result<void> {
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
                                 [](const shader::ShaderPushConstantRange& range) {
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

[[nodiscard]] auto MakeShaderModuleDesc(const shader::ShaderPackage& package, const char* debugName)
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
    auto validation = rhi::Validate(desc);
    if (validation.IsErr()) {
        return Result<rhi::ShaderModuleDesc>::Err(std::move(validation).TakeError());
    }
    return Result<rhi::ShaderModuleDesc>::Ok(desc);
}

[[nodiscard]] auto ValidateOverlayFrameContext(render::RenderOverlayFrameContext& context)
    -> Result<void> {
    if (context.sceneColorResource == frame_graph::kInvalidResourceHandle) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AnalyticGridOverlayPass: scene color resource is invalid",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (context.sceneDepthResource == frame_graph::kInvalidResourceHandle) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AnalyticGridOverlayPass: scene depth resource is invalid",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsDefinedColorFormat(context.sceneColorFormat)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AnalyticGridOverlayPass: scene color format is invalid",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!rhi::IsDepthFormat(context.sceneDepthFormat)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AnalyticGridOverlayPass: scene depth format is not a depth "
                                 "format",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (context.viewportWidth == 0 || context.viewportHeight == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AnalyticGridOverlayPass: viewport extent is zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsFinite(context.cameraPosition) || !IsFinite(context.viewProjectionMatrix)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "AnalyticGridOverlayPass: camera position or view-projection matrix is not finite",
            duct::ErrorSubsystem::Rendering);
    }

    const auto& builder = context.frameGraph.GetBuilder();
    const auto* sceneColor = builder.FindResourceDeclarationFor(context.sceneColorResource);
    if (sceneColor == nullptr || sceneColor->desc.format != context.sceneColorFormat) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "AnalyticGridOverlayPass: scene color resource format does not match context",
            duct::ErrorSubsystem::Rendering);
    }
    const auto* sceneDepth = builder.FindResourceDeclarationFor(context.sceneDepthResource);
    if (sceneDepth == nullptr || sceneDepth->desc.format != context.sceneDepthFormat) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "AnalyticGridOverlayPass: scene depth resource format does not match context",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto BuildPushConstants(const AnalyticGridOverlayConfig& config,
                                      const render::RenderOverlayFrameContext& context)
    -> AnalyticGridPushConstants {
    AnalyticGridPushConstants constants;
    constants.viewProjection = context.viewProjectionMatrix;
    constants.originExtent = math::float4{context.cameraPosition.x, config.planeY,
                                          context.cameraPosition.z, config.halfExtent};
    constants.spacingFadeLine = math::float4{
        config.minorSpacing, config.minorSpacing * static_cast<float>(config.majorLineEvery),
        config.lineWidthPixels, config.fadeStart};
    constants.packedColors[0] = PackUnorm8(config.minorColor);
    constants.packedColors[1] = PackUnorm8(config.majorColor);
    constants.packedColors[2] = PackUnorm8(config.axisXColor);
    constants.packedColors[3] = PackUnorm8(config.axisZColor);
    constants.cameraPosition = math::float4{context.cameraPosition.x, context.cameraPosition.y,
                                            context.cameraPosition.z, 0.0F};
    return constants;
}

} // namespace

auto ValidateAnalyticGridOverlayConfig(const AnalyticGridOverlayConfig& config) -> Result<void> {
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
    if (!IsFinite(config.planeY)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Analytic grid plane height must be finite",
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
        !IsFiniteColor(config.axisXColor) || !IsFiniteColor(config.axisZColor)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Analytic grid colors must be finite normalized RGBA values",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto AnalyticGridOverlayPass::Create(const AnalyticGridOverlayPassCreateDesc& desc)
    -> Result<std::shared_ptr<AnalyticGridOverlayPass>> {
    auto pass = std::shared_ptr<AnalyticGridOverlayPass>(new AnalyticGridOverlayPass());
    auto init = pass->Initialize(desc);
    if (init.IsErr()) {
        return Result<std::shared_ptr<AnalyticGridOverlayPass>>::Err(std::move(init).TakeError());
    }
    return Result<std::shared_ptr<AnalyticGridOverlayPass>>::Ok(std::move(pass));
}

AnalyticGridOverlayPass::~AnalyticGridOverlayPass() {
    DestroyResources();
}

auto AnalyticGridOverlayPass::SetConfig(const AnalyticGridOverlayConfig& config) -> Result<void> {
    auto validation = ValidateAnalyticGridOverlayConfig(config);
    if (validation.IsErr()) {
        return validation;
    }
    config_ = config;
    return Result<void>::Ok();
}

void AnalyticGridOverlayPass::Shutdown() noexcept {
    DestroyResources();
    device_ = nullptr;
}

auto AnalyticGridOverlayPass::Initialize(const AnalyticGridOverlayPassCreateDesc& desc)
    -> Result<void> {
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
    const rhi::ShaderBytecodeFormat expectedFormat = ExpectedShaderFormatForBackend(backend);
    if (expectedFormat == rhi::ShaderBytecodeFormat::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AnalyticGridOverlayPass unsupported RHI backend",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto vertexPackage =
        FindAnalyticGridPackage(*desc.shaderLibrary, shader::ShaderStage::Vertex, backend);
    if (vertexPackage.IsErr()) {
        return Result<void>::Err(std::move(vertexPackage).TakeError());
    }
    auto fragmentPackage =
        FindAnalyticGridPackage(*desc.shaderLibrary, shader::ShaderStage::Fragment, backend);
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
    return SetConfig(config_);
}

auto AnalyticGridOverlayPass::EnsurePipeline(rhi::Format sceneColorFormat,
                                             rhi::Format sceneDepthFormat) -> Result<void> {
    if (!device_ || !vertexShader_.IsValid() || !fragmentShader_.IsValid() ||
        !pipelineLayout_.IsValid()) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "AnalyticGridOverlayPass resources are not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsDefinedColorFormat(sceneColorFormat)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AnalyticGridOverlayPass scene color format is invalid",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!rhi::IsDepthFormat(sceneDepthFormat)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AnalyticGridOverlayPass scene depth format is invalid",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (pipeline_.IsValid() && pipelineSceneColorFormat_ == sceneColorFormat &&
        pipelineSceneDepthFormat_ == sceneDepthFormat) {
        return Result<void>::Ok();
    }

    DestroyPipeline();

    rhi::GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = vertexShader_;
    pipelineDesc.fragmentShader = fragmentShader_;
    pipelineDesc.pipelineLayout = pipelineLayout_;
    pipelineDesc.colorAttachmentFormat = sceneColorFormat;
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
    pipelineSceneColorFormat_ = sceneColorFormat;
    pipelineSceneDepthFormat_ = sceneDepthFormat;
    return Result<void>::Ok();
}

void AnalyticGridOverlayPass::DestroyPipeline() noexcept {
    if (device_ != nullptr && pipeline_.IsValid()) {
        device_->DestroyGraphicsPipeline(pipeline_);
    }
    pipeline_.Reset();
    pipelineSceneColorFormat_ = rhi::Format::Undefined;
    pipelineSceneDepthFormat_ = rhi::Format::Undefined;
}

void AnalyticGridOverlayPass::DestroyResources() noexcept {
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

auto AnalyticGridOverlayPass::Build(render::RenderOverlayFrameContext& context,
                                    render::RenderOverlayPhase phase) -> Result<void> {
    if (phase != render::RenderOverlayPhase::SceneColorBeforeTonemap) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Analytic grid overlay requires the pre-tonemap phase",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!config_.visible) {
        return Result<void>::Ok();
    }
    auto configValidation = ValidateAnalyticGridOverlayConfig(config_);
    if (configValidation.IsErr()) {
        return configValidation;
    }
    auto contextValidation = ValidateOverlayFrameContext(context);
    if (contextValidation.IsErr()) {
        return contextValidation;
    }
    auto pipeline = EnsurePipeline(context.sceneColorFormat, context.sceneDepthFormat);
    if (pipeline.IsErr()) {
        return pipeline;
    }

    const AnalyticGridPushConstants constants = BuildPushConstants(config_, context);
    auto& builder = context.frameGraph.GetBuilder();
    auto passResult = builder.BeginPass(
        kPassName, frame_graph::PassType::Graphics,
        [this, constants, width = context.viewportWidth, height = context.viewportHeight,
         sceneColor = context.sceneColorResource, sceneDepth = context.sceneDepthResource,
         sceneColorFormat = context.sceneColorFormat, sceneDepthFormat = context.sceneDepthFormat](
            frame_graph::ExecuteContext& ctx) -> Result<void> {
            auto sceneColorTexture =
                ctx.ResolveTexture(sceneColor, frame_graph::FrameAccessIntent::Write);
            if (sceneColorTexture.IsErr()) {
                return duct::PropagateError(std::move(sceneColorTexture).TakeError(),
                                            "Analytic grid scene color resolve failed");
            }
            auto sceneDepthTexture =
                ctx.ResolveTexture(sceneDepth, frame_graph::FrameAccessIntent::Read);
            if (sceneDepthTexture.IsErr()) {
                return duct::PropagateError(std::move(sceneDepthTexture).TakeError(),
                                            "Analytic grid scene depth resolve failed");
            }
            auto colorFinalState = ctx.ResolveAttachmentFinalState(sceneColor);
            if (colorFinalState.IsErr()) {
                return duct::PropagateError(std::move(colorFinalState).TakeError(),
                                            "Analytic grid color final state resolve failed");
            }

            rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
            renderingInfo.colorAttachment.target.texture = sceneColorTexture.Unwrap();
            renderingInfo.colorAttachment.format = sceneColorFormat;
            renderingInfo.colorAttachment.loadOp = rhi::LoadOp::Load;
            renderingInfo.colorAttachment.storeOp = rhi::StoreOp::Store;
            renderingInfo.colorAttachment.finalState = colorFinalState.Unwrap();
            renderingInfo.hasDepth = true;
            renderingInfo.depthAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
            renderingInfo.depthAttachment.target.texture = sceneDepthTexture.Unwrap();
            renderingInfo.depthAttachment.format = sceneDepthFormat;
            renderingInfo.depthAttachment.loadOp = rhi::LoadOp::Load;
            renderingInfo.depthAttachment.storeOp = rhi::StoreOp::DontCare;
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
        });
    if (passResult.IsErr()) {
        return passResult;
    }

    auto color = builder.SetColorAttachment(context.sceneColorResource, rhi::LoadOp::Load,
                                            rhi::StoreOp::Store);
    if (color.IsErr()) {
        return color;
    }
    return builder.SetDepthReadAttachment(context.sceneDepthResource, rhi::LoadOp::Load,
                                          rhi::StoreOp::DontCare);
}

} // namespace duct::render_overlays
