#include "editor_selection_outline.h"

#include "engine/core/math/epsilon.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_shader.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/rendering/shader_system/shader_types.h"
#include "engine/resource/resource_types/mesh_resource.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>
#include <string>
#include <utility>

namespace duct::render_overlays {

namespace {

constexpr rhi::Format kSelectionDepthFormat = rhi::Format::D32_SFloat;
constexpr rhi::Format kSelectionClassFormat = rhi::Format::R8G8B8A8_UNorm;
constexpr const char* kSelectionMaskPassName = "editor_selection_mask";
constexpr const char* kSelectionOutlinePassName = "editor_selection_outline";

struct alignas(16) SelectionMeshPushConstants {
    math::float4x4 viewProjection = math::float4x4::Identity();
    math::float4x4 worldFromLocal = math::float4x4::Identity();
};

struct alignas(16) SelectionOutlinePushConstants {
    math::float4 visibleColor{};
    math::float4 occludedColor{};
    math::float4 viewportAndDepth{};
};

static_assert(sizeof(SelectionMeshPushConstants) == 128);
static_assert(sizeof(SelectionOutlinePushConstants) == 48);

[[nodiscard]] auto IsFiniteColor(math::float4 color) noexcept -> bool {
    return std::isfinite(color.x) && std::isfinite(color.y) && std::isfinite(color.z) &&
           std::isfinite(color.w) && color.x >= 0.0F && color.x <= 1.0F && color.y >= 0.0F &&
           color.y <= 1.0F && color.z >= 0.0F && color.z <= 1.0F && color.w >= 0.0F &&
           color.w <= 1.0F;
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

[[nodiscard]] auto FindPackage(const shader::ShaderLibrary& library, const char* shaderId,
                               shader::ShaderStage stage, rhi::Backend backend)
    -> Result<shader::ShaderPackage> {
    shader::ShaderVariantKey key;
    key.shader = shader::ShaderId{shaderId};
    key.variant = kEditorSelectionShaderVariant;
    key.entryPoint = shader::ShaderEntryPointId{kEditorSelectionShaderEntryPoint};
    auto package = library.FindVariantStage(key, stage, backend);
    if (package.IsErr()) {
        return duct::PropagateError(std::move(package).TakeError(),
                                    std::string("EditorSelectionOutlinePass shader package ") +
                                        shaderId);
    }
    return package;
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

[[nodiscard]] auto IsSelected(core::SceneEntityId entity,
                              std::span<const core::SceneEntityId> selectedEntities) noexcept
    -> bool {
    return std::find(selectedEntities.begin(), selectedEntities.end(), entity) !=
           selectedEntities.end();
}

} // namespace

auto ValidateEditorSelectionOutlineConfig(const EditorSelectionOutlineConfig& config)
    -> Result<void> {
    if (!IsFiniteColor(config.visibleColor) || !IsFiniteColor(config.occludedColor)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor selection outline colors must be normalized RGBA",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!std::isfinite(config.thicknessPixels) || config.thicknessPixels < 1.0F ||
        config.thicknessPixels > 4.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor selection outline thickness must be within [1, 4] pixels",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!std::isfinite(config.depthBias) || config.depthBias < 0.0F || config.depthBias > 0.01F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor selection outline depth bias must be within [0, 0.01]",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto SelectEditorSelectionOverlayDraws(
    std::span<const render::RenderOverlayMeshDraw> availableDraws,
    std::span<const core::SceneEntityId> selectedEntities)
    -> Result<std::vector<render::RenderOverlayMeshDraw>> {
    std::vector<render::RenderOverlayMeshDraw> selectedDraws;
    selectedDraws.reserve(selectedEntities.size());
    for (const auto& draw : availableDraws) {
        if (draw.sourceSceneEntity.IsNull() || !draw.vertexBuffer.IsValid() ||
            !draw.indexBuffer.IsValid() || draw.indexCount == 0 ||
            !math::IsFinite(draw.worldFromLocal)) {
            return Result<std::vector<render::RenderOverlayMeshDraw>>::Err(
                ErrorCode::InvalidData,
                "Editor selection overlay received an invalid mesh draw candidate",
                duct::ErrorSubsystem::Rendering);
        }
        if (draw.kind == render::RenderOverlayMeshKind::StaticMesh &&
            draw.coverage == render::RenderOverlaySurfaceCoverage::Opaque &&
            IsSelected(draw.sourceSceneEntity, selectedEntities)) {
            selectedDraws.push_back(draw);
        }
    }
    return Result<std::vector<render::RenderOverlayMeshDraw>>::Ok(std::move(selectedDraws));
}

auto EditorSelectionOutlinePass::Create(const EditorSelectionOutlinePassCreateDesc& desc)
    -> Result<std::shared_ptr<EditorSelectionOutlinePass>> {
    auto pass = std::shared_ptr<EditorSelectionOutlinePass>(new EditorSelectionOutlinePass());
    auto initialized = pass->Initialize(desc);
    if (initialized.IsErr()) {
        return Result<std::shared_ptr<EditorSelectionOutlinePass>>::Err(
            std::move(initialized).TakeError());
    }
    return Result<std::shared_ptr<EditorSelectionOutlinePass>>::Ok(std::move(pass));
}

EditorSelectionOutlinePass::~EditorSelectionOutlinePass() {
    DestroyResources();
}

auto EditorSelectionOutlinePass::SetConfig(const EditorSelectionOutlineConfig& config)
    -> Result<void> {
    auto validation = ValidateEditorSelectionOutlineConfig(config);
    if (validation.IsErr()) {
        return validation;
    }
    config_ = config;
    return Result<void>::Ok();
}

auto EditorSelectionOutlinePass::SetFrameSelection(
    std::span<const render::RenderOverlayMeshDraw> availableDraws,
    std::span<const core::SceneEntityId> selectedEntities) -> Result<void> {
    frameDiagnostics_ = {
        .requestedEntityCount = selectedEntities.size(),
        .availableDrawCount = availableDraws.size(),
    };
    auto selected = SelectEditorSelectionOverlayDraws(availableDraws, selectedEntities);
    if (selected.IsErr()) {
        ClearFrameSelection();
        return Result<void>::Err(std::move(selected).TakeError());
    }
    frameDraws_ = std::move(selected).Unwrap();
    frameDiagnostics_.selectedOpaqueDrawCount = frameDraws_.size();
    return Result<void>::Ok();
}

void EditorSelectionOutlinePass::ClearFrameSelection() noexcept {
    frameDraws_.clear();
    frameDiagnostics_ = {};
    selectionDepthResource_ = frame_graph::kInvalidResourceHandle;
    selectionClassResource_ = frame_graph::kInvalidResourceHandle;
}

auto EditorSelectionOutlinePass::FrameDraws() const noexcept
    -> std::span<const render::RenderOverlayMeshDraw> {
    return frameDraws_;
}

auto EditorSelectionOutlinePass::FrameDiagnostics() const noexcept
    -> const EditorSelectionOutlineFrameDiagnostics& {
    return frameDiagnostics_;
}

void EditorSelectionOutlinePass::Shutdown() noexcept {
    DestroyResources();
    device_ = nullptr;
}

auto EditorSelectionOutlinePass::Initialize(const EditorSelectionOutlinePassCreateDesc& desc)
    -> Result<void> {
    if (desc.device == nullptr || desc.shaderLibrary == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorSelectionOutlinePass requires device and shader library",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.device->GetFeatureProfile().maxPushConstantBytes <
        sizeof(SelectionMeshPushConstants)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorSelectionOutlinePass requires 128 push constant bytes",
                                 duct::ErrorSubsystem::Rendering);
    }

    device_ = desc.device;
    const auto backend = device_->GetBackend();
    const auto expectedFormat = ExpectedShaderFormatForBackend(backend);
    if (expectedFormat == rhi::ShaderBytecodeFormat::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorSelectionOutlinePass unsupported RHI backend",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto createShader = [&](const char* shaderId, shader::ShaderStage stage, const char* debugName,
                            rhi::ShaderHandle& destination) -> Result<void> {
        auto package = FindPackage(*desc.shaderLibrary, shaderId, stage, backend);
        if (package.IsErr()) {
            return Result<void>::Err(std::move(package).TakeError());
        }
        if (package.Unwrap().bytecode.format != expectedFormat) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "EditorSelectionOutlinePass shader bytecode does not match the RHI backend",
                duct::ErrorSubsystem::Rendering);
        }
        auto moduleDesc = MakeShaderModuleDesc(package.Unwrap(), debugName);
        if (moduleDesc.IsErr()) {
            return Result<void>::Err(std::move(moduleDesc).TakeError());
        }
        auto module = device_->CreateShaderModule(moduleDesc.Unwrap());
        if (module.IsErr()) {
            return Result<void>::Err(std::move(module).TakeError());
        }
        destination = module.Unwrap();
        return Result<void>::Ok();
    };

    auto fail = [this](Error error) -> Result<void> {
        DestroyResources();
        return Result<void>::Err(std::move(error));
    };
    auto created = createShader(kEditorSelectionMaskShaderId, shader::ShaderStage::Vertex,
                                "editor_selection_mask_vs", maskVertexShader_);
    if (created.IsErr()) {
        return fail(std::move(created).TakeError());
    }
    created = createShader(kEditorSelectionMaskShaderId, shader::ShaderStage::Fragment,
                           "editor_selection_mask_fs", maskFragmentShader_);
    if (created.IsErr()) {
        return fail(std::move(created).TakeError());
    }
    created = createShader(kEditorSelectionOutlineShaderId, shader::ShaderStage::Vertex,
                           "editor_selection_outline_vs", outlineVertexShader_);
    if (created.IsErr()) {
        return fail(std::move(created).TakeError());
    }
    created = createShader(kEditorSelectionOutlineShaderId, shader::ShaderStage::Fragment,
                           "editor_selection_outline_fs", outlineFragmentShader_);
    if (created.IsErr()) {
        return fail(std::move(created).TakeError());
    }

    rhi::PushConstantRange maskRange{
        .stages = rhi::ShaderStageMask::Vertex,
        .offset = 0,
        .size = sizeof(SelectionMeshPushConstants),
    };
    rhi::PipelineLayoutDesc maskLayoutDesc;
    maskLayoutDesc.pushConstantRanges = std::span<const rhi::PushConstantRange>(&maskRange, 1);
    maskLayoutDesc.debugName = "editor_selection_mask_pipeline_layout";
    auto maskLayout = device_->CreatePipelineLayout(maskLayoutDesc);
    if (maskLayout.IsErr()) {
        return fail(std::move(maskLayout).TakeError());
    }
    maskPipelineLayout_ = maskLayout.Unwrap();

    std::array<rhi::BindGroupLayoutEntry, 3> bindings{{
        {.binding = 0,
         .type = rhi::BindingType::CombinedImageSampler,
         .stages = rhi::ShaderStageMask::Fragment},
        {.binding = 1,
         .type = rhi::BindingType::CombinedImageSampler,
         .stages = rhi::ShaderStageMask::Fragment},
        {.binding = 2,
         .type = rhi::BindingType::CombinedImageSampler,
         .stages = rhi::ShaderStageMask::Fragment},
    }};
    rhi::BindGroupLayoutDesc bindGroupLayoutDesc;
    bindGroupLayoutDesc.bindings = bindings;
    bindGroupLayoutDesc.debugName = "editor_selection_outline_bind_group_layout";
    auto bindGroupLayout = device_->CreateBindGroupLayout(bindGroupLayoutDesc);
    if (bindGroupLayout.IsErr()) {
        return fail(std::move(bindGroupLayout).TakeError());
    }
    outlineBindGroupLayout_ = bindGroupLayout.Unwrap();

    rhi::PushConstantRange outlineRange{
        .stages = rhi::ShaderStageMask::Fragment,
        .offset = 0,
        .size = sizeof(SelectionOutlinePushConstants),
    };
    const std::array<rhi::BindGroupLayoutHandle, 1> layouts{outlineBindGroupLayout_};
    rhi::PipelineLayoutDesc outlineLayoutDesc;
    outlineLayoutDesc.bindGroupLayouts = layouts;
    outlineLayoutDesc.pushConstantRanges =
        std::span<const rhi::PushConstantRange>(&outlineRange, 1);
    outlineLayoutDesc.debugName = "editor_selection_outline_pipeline_layout";
    auto outlineLayout = device_->CreatePipelineLayout(outlineLayoutDesc);
    if (outlineLayout.IsErr()) {
        return fail(std::move(outlineLayout).TakeError());
    }
    outlinePipelineLayout_ = outlineLayout.Unwrap();

    rhi::SamplerDesc samplerDesc;
    samplerDesc.minFilter = rhi::FilterMode::Nearest;
    samplerDesc.magFilter = rhi::FilterMode::Nearest;
    samplerDesc.mipFilter = rhi::FilterMode::Nearest;
    samplerDesc.addressU = rhi::AddressMode::ClampToEdge;
    samplerDesc.addressV = rhi::AddressMode::ClampToEdge;
    samplerDesc.addressW = rhi::AddressMode::ClampToEdge;
    samplerDesc.debugName = "editor_selection_outline_sampler";
    auto sampler = device_->CreateSampler(samplerDesc);
    if (sampler.IsErr()) {
        return fail(std::move(sampler).TakeError());
    }
    sampler_ = sampler.Unwrap();
    return SetConfig(config_);
}

auto EditorSelectionOutlinePass::EnsureMaskPipeline(rhi::Format selectionDepthFormat,
                                                    rhi::Format selectionClassFormat)
    -> Result<void> {
    if (maskPipeline_.IsValid() && pipelineSelectionDepthFormat_ == selectionDepthFormat &&
        pipelineSelectionClassFormat_ == selectionClassFormat) {
        return Result<void>::Ok();
    }
    if (maskPipeline_.IsValid()) {
        device_->DestroyGraphicsPipeline(maskPipeline_);
        maskPipeline_.Reset();
    }
    const std::array<rhi::VertexAttributeDesc, 1> attributes{{
        {.location = 0, .format = rhi::VertexFormat::Float32x3, .offset = 0},
    }};
    const rhi::VertexBufferLayoutDesc vertexLayout{
        .binding = 0,
        .stride = static_cast<std::uint32_t>(sizeof(resource::StaticMeshVertex)),
        .attributes = attributes,
    };
    rhi::GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = maskVertexShader_;
    pipelineDesc.fragmentShader = maskFragmentShader_;
    pipelineDesc.pipelineLayout = maskPipelineLayout_;
    pipelineDesc.colorAttachmentFormat = selectionClassFormat;
    pipelineDesc.vertexBuffers = std::span<const rhi::VertexBufferLayoutDesc>(&vertexLayout, 1);
    pipelineDesc.depthStencil.depthTestEnable = true;
    pipelineDesc.depthStencil.depthWriteEnable = true;
    pipelineDesc.depthStencil.depthCompareOp = rhi::CompareOp::Less;
    pipelineDesc.depthStencil.depthAttachmentFormat = selectionDepthFormat;
    pipelineDesc.debugName = "editor_selection_mask_pipeline";
    auto pipeline = device_->CreateGraphicsPipeline(pipelineDesc);
    if (pipeline.IsErr()) {
        return Result<void>::Err(std::move(pipeline).TakeError());
    }
    maskPipeline_ = pipeline.Unwrap();
    pipelineSelectionDepthFormat_ = selectionDepthFormat;
    pipelineSelectionClassFormat_ = selectionClassFormat;
    return Result<void>::Ok();
}

auto EditorSelectionOutlinePass::EnsureOutlinePipeline(rhi::Format viewportColorFormat)
    -> Result<void> {
    if (outlinePipeline_.IsValid() && pipelineViewportColorFormat_ == viewportColorFormat) {
        return Result<void>::Ok();
    }
    if (outlinePipeline_.IsValid()) {
        device_->DestroyGraphicsPipeline(outlinePipeline_);
        outlinePipeline_.Reset();
    }
    rhi::GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = outlineVertexShader_;
    pipelineDesc.fragmentShader = outlineFragmentShader_;
    pipelineDesc.pipelineLayout = outlinePipelineLayout_;
    pipelineDesc.colorAttachmentFormat = viewportColorFormat;
    pipelineDesc.colorBlend = rhi::ColorBlendState::AlphaBlend();
    pipelineDesc.debugName = "editor_selection_outline_pipeline";
    auto pipeline = device_->CreateGraphicsPipeline(pipelineDesc);
    if (pipeline.IsErr()) {
        return Result<void>::Err(std::move(pipeline).TakeError());
    }
    outlinePipeline_ = pipeline.Unwrap();
    pipelineViewportColorFormat_ = viewportColorFormat;
    return Result<void>::Ok();
}

auto EditorSelectionOutlinePass::EnsureFrameBindGroups(std::uint32_t framesInFlight)
    -> Result<void> {
    if (framesInFlight == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor selection outline requires a frame lifecycle",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (frameBindGroups_.size() == framesInFlight) {
        return Result<void>::Ok();
    }
    for (const auto handle : frameBindGroups_) {
        device_->FreeBindGroup(handle);
    }
    frameBindGroups_.clear();
    frameBindGroups_.reserve(framesInFlight);
    for (std::uint32_t index = 0; index < framesInFlight; ++index) {
        auto bindGroup = device_->AllocateBindGroup(outlineBindGroupLayout_);
        if (bindGroup.IsErr()) {
            for (const auto handle : frameBindGroups_) {
                device_->FreeBindGroup(handle);
            }
            frameBindGroups_.clear();
            return Result<void>::Err(std::move(bindGroup).TakeError());
        }
        frameBindGroups_.push_back(bindGroup.Unwrap());
    }
    return Result<void>::Ok();
}

auto EditorSelectionOutlinePass::Build(render::RenderOverlayFrameContext& context,
                                       render::RenderOverlayPhase phase) -> Result<void> {
    if (!device_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "EditorSelectionOutlinePass is not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (context.viewportWidth == 0 || context.viewportHeight == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor selection outline viewport extent is zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    switch (phase) {
    case render::RenderOverlayPhase::SceneColorBeforeTonemap:
        return BuildSelectionMask(context);
    case render::RenderOverlayPhase::ViewportColorAfterTonemap:
        return BuildOutlineComposite(context);
    }
    return Result<void>::Err(ErrorCode::InvalidData,
                             "EditorSelectionOutlinePass received an unsupported phase",
                             duct::ErrorSubsystem::Rendering);
}

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // frame-local callbacks capture aligned matrix/color payloads
#endif

auto EditorSelectionOutlinePass::BuildSelectionMask(render::RenderOverlayFrameContext& context)
    -> Result<void> {
    selectionDepthResource_ = frame_graph::kInvalidResourceHandle;
    selectionClassResource_ = frame_graph::kInvalidResourceHandle;
    if (frameDraws_.empty()) {
        return Result<void>::Ok();
    }
    if (!math::IsFinite(context.viewProjectionMatrix)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor selection outline camera matrix must be finite",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto pipeline = EnsureMaskPipeline(kSelectionDepthFormat, kSelectionClassFormat);
    if (pipeline.IsErr()) {
        return pipeline;
    }

    auto& builder = context.frameGraph.GetBuilder();
    auto depth = builder.CreateTexture(frame_graph::FrameGraphTextureDesc{
        .width = context.viewportWidth,
        .height = context.viewportHeight,
        .usage = rhi::TextureUsage::DepthStencilAttachment | rhi::TextureUsage::Sampled,
        .format = kSelectionDepthFormat,
        .optimizedClearValue = rhi::TextureOptimizedClearValue{.depth = 1.0F},
        .debugName = "EditorSelectionDepth",
    });
    if (depth.IsErr()) {
        return Result<void>::Err(std::move(depth).TakeError());
    }
    auto selectionClass = builder.CreateTexture(frame_graph::FrameGraphTextureDesc{
        .width = context.viewportWidth,
        .height = context.viewportHeight,
        .usage = rhi::TextureUsage::ColorAttachment | rhi::TextureUsage::Sampled,
        .format = kSelectionClassFormat,
        .optimizedClearValue = rhi::TextureOptimizedClearValue{.color = {0, 0, 0, 0}},
        .debugName = "EditorSelectionClass",
    });
    if (selectionClass.IsErr()) {
        return Result<void>::Err(std::move(selectionClass).TakeError());
    }
    selectionDepthResource_ = depth.Unwrap();
    selectionClassResource_ = selectionClass.Unwrap();

    const auto draws = frameDraws_;
    const auto viewProjection = context.viewProjectionMatrix;
    auto pass = builder.BeginPass(
        kSelectionMaskPassName, frame_graph::PassType::Graphics,
        [this, draws, viewProjection, width = context.viewportWidth,
         height = context.viewportHeight, depthResource = selectionDepthResource_,
         classResource =
             selectionClassResource_](frame_graph::ExecuteContext& ctx) -> Result<void> {
            auto depthTexture =
                ctx.ResolveTexture(depthResource, frame_graph::FrameAccessIntent::Write);
            if (depthTexture.IsErr()) {
                return Result<void>::Err(std::move(depthTexture).TakeError());
            }
            auto classTexture =
                ctx.ResolveTexture(classResource, frame_graph::FrameAccessIntent::Write);
            if (classTexture.IsErr()) {
                return Result<void>::Err(std::move(classTexture).TakeError());
            }
            auto classFinal = ctx.ResolveAttachmentFinalState(classResource);
            if (classFinal.IsErr()) {
                return Result<void>::Err(std::move(classFinal).TakeError());
            }

            rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
            renderingInfo.colorAttachment.target.texture = classTexture.Unwrap();
            renderingInfo.colorAttachment.format = kSelectionClassFormat;
            renderingInfo.colorAttachment.clearColor = {0, 0, 0, 0};
            renderingInfo.colorAttachment.loadOp = rhi::LoadOp::Clear;
            renderingInfo.colorAttachment.storeOp = rhi::StoreOp::Store;
            renderingInfo.colorAttachment.finalState = classFinal.Unwrap();
            renderingInfo.hasDepth = true;
            renderingInfo.depthAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
            renderingInfo.depthAttachment.target.texture = depthTexture.Unwrap();
            renderingInfo.depthAttachment.format = kSelectionDepthFormat;
            renderingInfo.depthAttachment.clearDepth = 1.0F;
            renderingInfo.depthAttachment.loadOp = rhi::LoadOp::Clear;
            renderingInfo.depthAttachment.storeOp = rhi::StoreOp::Store;
            renderingInfo.depthAttachment.finalState = rhi::ResourceState::DepthWrite;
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
            auto result = ctx.commandList.SetPipeline(maskPipeline_);
            if (result.IsErr()) {
                return failInPass(result);
            }
            result = ctx.commandList.SetViewport(
                {0, 0, static_cast<float>(width), static_cast<float>(height), 0, 1});
            if (result.IsErr()) {
                return failInPass(result);
            }
            result = ctx.commandList.SetScissor({0, 0, width, height});
            if (result.IsErr()) {
                return failInPass(result);
            }
            for (const auto& draw : draws) {
                result = ctx.commandList.SetVertexBuffer(draw.vertexBuffer);
                if (result.IsErr()) {
                    return failInPass(result);
                }
                result = ctx.commandList.SetIndexBuffer(draw.indexBuffer);
                if (result.IsErr()) {
                    return failInPass(result);
                }
                const SelectionMeshPushConstants constants{
                    .viewProjection = viewProjection,
                    .worldFromLocal = draw.worldFromLocal,
                };
                result =
                    ctx.commandList.PushConstants(maskPipelineLayout_, rhi::ShaderStageMask::Vertex,
                                                  0, std::as_bytes(std::span{&constants, 1}));
                if (result.IsErr()) {
                    return failInPass(result);
                }
                result = ctx.commandList.DrawIndexed(draw.indexCount, 1, draw.firstIndex,
                                                     draw.vertexOffset, 0);
                if (result.IsErr()) {
                    return failInPass(result);
                }
            }
            return ctx.commandList.EndRendering();
        });
    if (pass.IsErr()) {
        return pass;
    }
    auto colorAttachment = builder.SetColorAttachment(selectionClassResource_, rhi::LoadOp::Clear,
                                                      rhi::StoreOp::Store);
    if (colorAttachment.IsErr()) {
        return colorAttachment;
    }
    return builder.SetDepthAttachment(selectionDepthResource_, rhi::LoadOp::Clear,
                                      rhi::StoreOp::Store);
}

auto EditorSelectionOutlinePass::BuildOutlineComposite(render::RenderOverlayFrameContext& context)
    -> Result<void> {
    if (frameDraws_.empty()) {
        return Result<void>::Ok();
    }
    if (selectionDepthResource_ == frame_graph::kInvalidResourceHandle ||
        selectionClassResource_ == frame_graph::kInvalidResourceHandle ||
        context.sceneDepthResource == frame_graph::kInvalidResourceHandle ||
        context.viewportColorResource == frame_graph::kInvalidResourceHandle) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Editor selection outline resources are incomplete",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto pipeline = EnsureOutlinePipeline(context.viewportColorFormat);
    if (pipeline.IsErr()) {
        return pipeline;
    }
    auto bindGroups = EnsureFrameBindGroups(context.framesInFlight);
    if (bindGroups.IsErr()) {
        return bindGroups;
    }
    if (context.frameSlot >= frameBindGroups_.size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor selection outline frame slot is out of range",
                                 duct::ErrorSubsystem::Rendering);
    }

    const SelectionOutlinePushConstants constants{
        .visibleColor = config_.visibleColor,
        .occludedColor = config_.occludedColor,
        .viewportAndDepth = {1.0F / static_cast<float>(context.viewportWidth),
                             1.0F / static_cast<float>(context.viewportHeight),
                             config_.thicknessPixels, config_.depthBias},
    };
    const auto bindGroup = frameBindGroups_[context.frameSlot];
    const auto sceneDepthResource = context.sceneDepthResource;
    const auto selectionDepthResource = selectionDepthResource_;
    const auto selectionClassResource = selectionClassResource_;
    const auto viewportColorResource = context.viewportColorResource;
    auto& builder = context.frameGraph.GetBuilder();
    auto pass = builder.BeginPass(
        kSelectionOutlinePassName, frame_graph::PassType::Graphics,
        [this, bindGroup, constants, sceneDepthResource, selectionDepthResource,
         selectionClassResource, viewportColorResource, width = context.viewportWidth,
         height = context.viewportHeight, viewportColorFormat = context.viewportColorFormat](
            frame_graph::ExecuteContext& ctx) -> Result<void> {
            auto sceneDepth =
                ctx.ResolveTexture(sceneDepthResource, frame_graph::FrameAccessIntent::Read);
            if (sceneDepth.IsErr()) {
                return Result<void>::Err(std::move(sceneDepth).TakeError());
            }
            auto selectionDepth =
                ctx.ResolveTexture(selectionDepthResource, frame_graph::FrameAccessIntent::Read);
            if (selectionDepth.IsErr()) {
                return Result<void>::Err(std::move(selectionDepth).TakeError());
            }
            auto selectionClass =
                ctx.ResolveTexture(selectionClassResource, frame_graph::FrameAccessIntent::Read);
            if (selectionClass.IsErr()) {
                return Result<void>::Err(std::move(selectionClass).TakeError());
            }
            auto viewportColor =
                ctx.ResolveTexture(viewportColorResource, frame_graph::FrameAccessIntent::Write);
            if (viewportColor.IsErr()) {
                return Result<void>::Err(std::move(viewportColor).TakeError());
            }
            auto finalState = ctx.ResolveAttachmentFinalState(viewportColorResource);
            if (finalState.IsErr()) {
                return Result<void>::Err(std::move(finalState).TakeError());
            }
            std::array<rhi::BindGroupWrite, 3> writes{{
                {.bindGroup = bindGroup,
                 .binding = 0,
                 .type = rhi::BindingType::CombinedImageSampler,
                 .image = {.texture = sceneDepth.Unwrap(), .sampler = sampler_}},
                {.bindGroup = bindGroup,
                 .binding = 1,
                 .type = rhi::BindingType::CombinedImageSampler,
                 .image = {.texture = selectionDepth.Unwrap(), .sampler = sampler_}},
                {.bindGroup = bindGroup,
                 .binding = 2,
                 .type = rhi::BindingType::CombinedImageSampler,
                 .image = {.texture = selectionClass.Unwrap(), .sampler = sampler_}},
            }};
            auto update = device_->UpdateBindGroup(writes);
            if (update.IsErr()) {
                return update;
            }

            rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
            renderingInfo.colorAttachment.target.texture = viewportColor.Unwrap();
            renderingInfo.colorAttachment.format = viewportColorFormat;
            renderingInfo.colorAttachment.loadOp = rhi::LoadOp::Load;
            renderingInfo.colorAttachment.storeOp = rhi::StoreOp::Store;
            renderingInfo.colorAttachment.finalState = finalState.Unwrap();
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
            auto result = ctx.commandList.SetPipeline(outlinePipeline_);
            if (result.IsErr()) {
                return failInPass(result);
            }
            result = ctx.commandList.SetViewport(
                {0, 0, static_cast<float>(width), static_cast<float>(height), 0, 1});
            if (result.IsErr()) {
                return failInPass(result);
            }
            result = ctx.commandList.SetScissor({0, 0, width, height});
            if (result.IsErr()) {
                return failInPass(result);
            }
            result = ctx.commandList.SetBindGroup(0, outlinePipelineLayout_, bindGroup);
            if (result.IsErr()) {
                return failInPass(result);
            }
            result = ctx.commandList.PushConstants(outlinePipelineLayout_,
                                                   rhi::ShaderStageMask::Fragment, 0,
                                                   std::as_bytes(std::span{&constants, 1}));
            if (result.IsErr()) {
                return failInPass(result);
            }
            result = ctx.commandList.Draw(3);
            if (result.IsErr()) {
                return failInPass(result);
            }
            return ctx.commandList.EndRendering();
        });
    if (pass.IsErr()) {
        return pass;
    }
    auto sceneDepthRead = builder.Read(sceneDepthResource, rhi::ResourceState::ShaderRead,
                                       frame_graph::FrameAccessStage::FragmentShader,
                                       frame_graph::FrameQueueIntent::Graphics);
    if (sceneDepthRead.IsErr()) {
        return sceneDepthRead;
    }
    auto selectionDepthRead = builder.Read(selectionDepthResource, rhi::ResourceState::ShaderRead,
                                           frame_graph::FrameAccessStage::FragmentShader,
                                           frame_graph::FrameQueueIntent::Graphics);
    if (selectionDepthRead.IsErr()) {
        return selectionDepthRead;
    }
    auto selectionClassRead = builder.Read(selectionClassResource, rhi::ResourceState::ShaderRead,
                                           frame_graph::FrameAccessStage::FragmentShader,
                                           frame_graph::FrameQueueIntent::Graphics);
    if (selectionClassRead.IsErr()) {
        return selectionClassRead;
    }
    return builder.SetColorAttachment(viewportColorResource, rhi::LoadOp::Load,
                                      rhi::StoreOp::Store);
}

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

void EditorSelectionOutlinePass::DestroyPipelines() noexcept {
    if (device_ && outlinePipeline_.IsValid()) {
        device_->DestroyGraphicsPipeline(outlinePipeline_);
    }
    outlinePipeline_.Reset();
    if (device_ && maskPipeline_.IsValid()) {
        device_->DestroyGraphicsPipeline(maskPipeline_);
    }
    maskPipeline_.Reset();
    pipelineSelectionDepthFormat_ = rhi::Format::Undefined;
    pipelineSelectionClassFormat_ = rhi::Format::Undefined;
    pipelineViewportColorFormat_ = rhi::Format::Undefined;
}

void EditorSelectionOutlinePass::DestroyResources() noexcept {
    ClearFrameSelection();
    DestroyPipelines();
    if (device_) {
        for (const auto bindGroup : frameBindGroups_) {
            device_->FreeBindGroup(bindGroup);
        }
    }
    frameBindGroups_.clear();
    if (device_ && sampler_.IsValid()) {
        device_->DestroySampler(sampler_);
    }
    sampler_.Reset();
    if (device_ && outlinePipelineLayout_.IsValid()) {
        device_->DestroyPipelineLayout(outlinePipelineLayout_);
    }
    outlinePipelineLayout_.Reset();
    if (device_ && maskPipelineLayout_.IsValid()) {
        device_->DestroyPipelineLayout(maskPipelineLayout_);
    }
    maskPipelineLayout_.Reset();
    if (device_ && outlineBindGroupLayout_.IsValid()) {
        device_->DestroyBindGroupLayout(outlineBindGroupLayout_);
    }
    outlineBindGroupLayout_.Reset();
    if (device_ && outlineFragmentShader_.IsValid()) {
        device_->DestroyShaderModule(outlineFragmentShader_);
    }
    outlineFragmentShader_.Reset();
    if (device_ && outlineVertexShader_.IsValid()) {
        device_->DestroyShaderModule(outlineVertexShader_);
    }
    outlineVertexShader_.Reset();
    if (device_ && maskFragmentShader_.IsValid()) {
        device_->DestroyShaderModule(maskFragmentShader_);
    }
    maskFragmentShader_.Reset();
    if (device_ && maskVertexShader_.IsValid()) {
        device_->DestroyShaderModule(maskVertexShader_);
    }
    maskVertexShader_.Reset();
}

} // namespace duct::render_overlays
