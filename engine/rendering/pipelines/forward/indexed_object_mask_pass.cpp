#include "indexed_object_mask_pass.h"

#include "engine/core/error/error_code.h"
#include "engine/core/math/epsilon.h"
#include "engine/rendering/frame_graph/frame_graph.h"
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
#include <span>
#include <string>
#include <utility>

namespace duct::render_pipeline_forward {

namespace {

constexpr rhi::Format kSelectionDepthFormat = rhi::Format::D32_SFloat;
constexpr rhi::Format kSelectionClassFormat = rhi::Format::R8G8B8A8_UNorm;

struct alignas(16) IndexedObjectMaskPushConstants {
    math::float4x4 viewProjection = math::float4x4::Identity();
    math::float4x4 worldFromLocal = math::float4x4::Identity();
};

static_assert(sizeof(IndexedObjectMaskPushConstants) == 128);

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

[[nodiscard]] auto FindPackage(const shader::ShaderLibrary& library, shader::ShaderStage stage,
                               rhi::Backend backend) -> Result<shader::ShaderPackage> {
    shader::ShaderVariantKey key;
    key.shader = shader::ShaderId{kIndexedObjectMaskShaderId};
    key.variant = kIndexedObjectMaskShaderVariant;
    key.entryPoint = shader::ShaderEntryPointId{kIndexedObjectMaskShaderEntryPoint};
    auto package = library.FindVariantStage(key, stage, backend);
    if (package.IsErr()) {
        return duct::PropagateError(std::move(package).TakeError(),
                                    "IndexedObjectMaskPass shader package");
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

[[nodiscard]] auto IsValidPreparedRecord(const IndexedGeometryRecord& record) noexcept -> bool {
    return !record.sourceSceneEntity.IsNull() && record.vertexBuffer.IsValid() &&
           record.indexBuffer.IsValid() && record.indexCount > 0 &&
           math::IsFinite(record.worldFromLocal);
}

} // namespace

auto IndexedObjectMaskPass::Create(const IndexedObjectMaskPassCreateDesc& desc)
    -> Result<std::unique_ptr<IndexedObjectMaskPass>> {
    auto pass = std::unique_ptr<IndexedObjectMaskPass>(new IndexedObjectMaskPass());
    auto initialized = pass->Initialize(desc);
    if (initialized.IsErr()) {
        return Result<std::unique_ptr<IndexedObjectMaskPass>>::Err(
            std::move(initialized).TakeError());
    }
    return Result<std::unique_ptr<IndexedObjectMaskPass>>::Ok(std::move(pass));
}

IndexedObjectMaskPass::~IndexedObjectMaskPass() {
    DestroyResources();
}

auto IndexedObjectMaskPass::FrameDiagnostics() const noexcept
    -> const render::ObjectMaskFrameDiagnostics& {
    return diagnostics_;
}

void IndexedObjectMaskPass::ClearPublishedBindings() noexcept {
    publishedBindings_ = {};
}

void IndexedObjectMaskPass::Shutdown() noexcept {
    DestroyResources();
    device_ = nullptr;
}

auto IndexedObjectMaskPass::Initialize(const IndexedObjectMaskPassCreateDesc& desc)
    -> Result<void> {
    if (desc.device == nullptr || desc.shaderLibrary == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "IndexedObjectMaskPass requires device and shader library",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.device->GetFeatureProfile().maxPushConstantBytes <
        sizeof(IndexedObjectMaskPushConstants)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "IndexedObjectMaskPass requires 128 push constant bytes",
                                 duct::ErrorSubsystem::Rendering);
    }

    device_ = desc.device;
    const auto backend = device_->GetBackend();
    const auto expectedFormat = ExpectedShaderFormatForBackend(backend);
    if (expectedFormat == rhi::ShaderBytecodeFormat::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "IndexedObjectMaskPass unsupported RHI backend",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto createShader = [&](shader::ShaderStage stage, const char* debugName,
                            rhi::ShaderHandle& destination) -> Result<void> {
        auto package = FindPackage(*desc.shaderLibrary, stage, backend);
        if (package.IsErr()) {
            return Result<void>::Err(std::move(package).TakeError());
        }
        if (package.Unwrap().bytecode.format != expectedFormat) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "IndexedObjectMaskPass shader bytecode does not match the RHI backend",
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
    auto created =
        createShader(shader::ShaderStage::Vertex, "indexed_object_mask_vs", vertexShader_);
    if (created.IsErr()) {
        return fail(std::move(created).TakeError());
    }
    created =
        createShader(shader::ShaderStage::Fragment, "indexed_object_mask_fs", fragmentShader_);
    if (created.IsErr()) {
        return fail(std::move(created).TakeError());
    }

    rhi::PushConstantRange maskRange{
        .stages = rhi::ShaderStageMask::Vertex,
        .offset = 0,
        .size = sizeof(IndexedObjectMaskPushConstants),
    };
    rhi::PipelineLayoutDesc layoutDesc;
    layoutDesc.pushConstantRanges = std::span<const rhi::PushConstantRange>(&maskRange, 1);
    layoutDesc.debugName = "indexed_object_mask_pipeline_layout";
    auto layout = device_->CreatePipelineLayout(layoutDesc);
    if (layout.IsErr()) {
        return fail(std::move(layout).TakeError());
    }
    pipelineLayout_ = layout.Unwrap();
    return Result<void>::Ok();
}

auto IndexedObjectMaskPass::EnsurePipeline(rhi::Format selectionDepthFormat,
                                           rhi::Format selectionClassFormat) -> Result<void> {
    if (pipeline_.IsValid() && pipelineSelectionDepthFormat_ == selectionDepthFormat &&
        pipelineSelectionClassFormat_ == selectionClassFormat) {
        return Result<void>::Ok();
    }
    if (pipeline_.IsValid()) {
        device_->DestroyGraphicsPipeline(pipeline_);
        pipeline_.Reset();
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
    pipelineDesc.vertexShader = vertexShader_;
    pipelineDesc.fragmentShader = fragmentShader_;
    pipelineDesc.pipelineLayout = pipelineLayout_;
    pipelineDesc.colorAttachmentFormat = selectionClassFormat;
    pipelineDesc.vertexBuffers = std::span<const rhi::VertexBufferLayoutDesc>(&vertexLayout, 1);
    pipelineDesc.depthStencil.depthTestEnable = true;
    pipelineDesc.depthStencil.depthWriteEnable = true;
    pipelineDesc.depthStencil.depthCompareOp = rhi::CompareOp::Less;
    pipelineDesc.depthStencil.depthAttachmentFormat = selectionDepthFormat;
    pipelineDesc.debugName = "indexed_object_mask_pipeline";
    auto pipeline = device_->CreateGraphicsPipeline(pipelineDesc);
    if (pipeline.IsErr()) {
        return Result<void>::Err(std::move(pipeline).TakeError());
    }
    pipeline_ = pipeline.Unwrap();
    pipelineSelectionDepthFormat_ = selectionDepthFormat;
    pipelineSelectionClassFormat_ = selectionClassFormat;
    return Result<void>::Ok();
}

auto IndexedObjectMaskPass::Build(const IndexedObjectMaskBuildDesc& desc)
    -> Result<render::ObjectMaskBindings> {
    ClearPublishedBindings();
    diagnostics_ = {
        .requestedEntityCount = desc.request.selectedSceneEntityIds.size(),
        .preparedGeometryCount = desc.preparedGeometry.size(),
    };
    if (device_ == nullptr) {
        return Result<render::ObjectMaskBindings>::Err(ErrorCode::NotInitialized,
                                                       "IndexedObjectMaskPass is not initialized",
                                                       duct::ErrorSubsystem::Rendering);
    }
    if (desc.frameGraph == nullptr) {
        return Result<render::ObjectMaskBindings>::Err(
            ErrorCode::InvalidData, "IndexedObjectMaskPass requires a frame graph",
            duct::ErrorSubsystem::Rendering);
    }
    if (render::IsEmpty(desc.request)) {
        return Result<render::ObjectMaskBindings>::Ok(publishedBindings_);
    }

    std::vector<IndexedGeometryRecord> selectedDraws;
    selectedDraws.reserve(desc.request.selectedSceneEntityIds.size());
    for (const auto& record : desc.preparedGeometry) {
        if (!IsValidPreparedRecord(record)) {
            ClearPublishedBindings();
            diagnostics_ = {};
            return Result<render::ObjectMaskBindings>::Err(
                ErrorCode::InvalidData, "IndexedObjectMaskPass received an invalid geometry record",
                duct::ErrorSubsystem::Rendering);
        }
        if (!IsSelected(record.sourceSceneEntity, desc.request.selectedSceneEntityIds)) {
            continue;
        }
        if (record.kind == IndexedGeometryKind::StaticMesh &&
            record.coverage == IndexedGeometryCoverage::Opaque) {
            selectedDraws.push_back(record);
        } else {
            ++diagnostics_.skippedUnsupportedCount;
        }
    }
    diagnostics_.selectedOpaqueStaticMeshCount = selectedDraws.size();
    if (selectedDraws.empty()) {
        return Result<render::ObjectMaskBindings>::Ok(publishedBindings_);
    }

    if (desc.extent.width == 0 || desc.extent.height == 0) {
        ClearPublishedBindings();
        diagnostics_ = {};
        return Result<render::ObjectMaskBindings>::Err(ErrorCode::InvalidData,
                                                       "IndexedObjectMaskPass extent is zero",
                                                       duct::ErrorSubsystem::Rendering);
    }
    if (!math::IsFinite(desc.viewProjection)) {
        ClearPublishedBindings();
        diagnostics_ = {};
        return Result<render::ObjectMaskBindings>::Err(
            ErrorCode::InvalidData, "IndexedObjectMaskPass camera matrix must be finite",
            duct::ErrorSubsystem::Rendering);
    }
    if (!render::IsValid(desc.identity)) {
        ClearPublishedBindings();
        diagnostics_ = {};
        return Result<render::ObjectMaskBindings>::Err(
            ErrorCode::InvalidData, "IndexedObjectMaskPass requires a valid frame/output identity",
            duct::ErrorSubsystem::Rendering);
    }

    auto pipeline = EnsurePipeline(kSelectionDepthFormat, kSelectionClassFormat);
    if (pipeline.IsErr()) {
        ClearPublishedBindings();
        diagnostics_ = {};
        return Result<render::ObjectMaskBindings>::Err(std::move(pipeline).TakeError());
    }

    auto& builder = desc.frameGraph->GetBuilder();
    auto depth = builder.CreateTexture(frame_graph::FrameGraphTextureDesc{
        .width = desc.extent.width,
        .height = desc.extent.height,
        .usage = rhi::TextureUsage::DepthStencilAttachment | rhi::TextureUsage::Sampled,
        .format = kSelectionDepthFormat,
        .optimizedClearValue = rhi::TextureOptimizedClearValue{.depth = 1.0F},
        .debugName = "IndexedObjectMaskDepth",
    });
    if (depth.IsErr()) {
        ClearPublishedBindings();
        diagnostics_ = {};
        return Result<render::ObjectMaskBindings>::Err(std::move(depth).TakeError());
    }
    auto selectionClass = builder.CreateTexture(frame_graph::FrameGraphTextureDesc{
        .width = desc.extent.width,
        .height = desc.extent.height,
        .usage = rhi::TextureUsage::ColorAttachment | rhi::TextureUsage::Sampled,
        .format = kSelectionClassFormat,
        .optimizedClearValue = rhi::TextureOptimizedClearValue{.color = {0, 0, 0, 0}},
        .debugName = "IndexedObjectMaskClass",
    });
    if (selectionClass.IsErr()) {
        ClearPublishedBindings();
        diagnostics_ = {};
        return Result<render::ObjectMaskBindings>::Err(std::move(selectionClass).TakeError());
    }
    const auto depthResource = depth.Unwrap();
    const auto classResource = selectionClass.Unwrap();

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // frame-local callbacks capture aligned matrix payloads
#endif
    const auto viewProjection = desc.viewProjection;
    const auto width = desc.extent.width;
    const auto height = desc.extent.height;
    auto pass = builder.BeginPass(
        kIndexedObjectMaskPassName, frame_graph::PassType::Graphics,
        [this, selectedDraws, viewProjection, width, height, depthResource,
         classResource](frame_graph::ExecuteContext& ctx) -> Result<void> {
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
            auto result = ctx.commandList.SetPipeline(pipeline_);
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
            for (const auto& draw : selectedDraws) {
                result = ctx.commandList.SetVertexBuffer(draw.vertexBuffer);
                if (result.IsErr()) {
                    return failInPass(result);
                }
                result = ctx.commandList.SetIndexBuffer(draw.indexBuffer);
                if (result.IsErr()) {
                    return failInPass(result);
                }
                const IndexedObjectMaskPushConstants constants{
                    .viewProjection = viewProjection,
                    .worldFromLocal = draw.worldFromLocal,
                };
                result =
                    ctx.commandList.PushConstants(pipelineLayout_, rhi::ShaderStageMask::Vertex, 0,
                                                  std::as_bytes(std::span{&constants, 1}));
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
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
    if (pass.IsErr()) {
        ClearPublishedBindings();
        diagnostics_ = {};
        return Result<render::ObjectMaskBindings>::Err(std::move(pass).TakeError());
    }
    auto colorAttachment =
        builder.SetColorAttachment(classResource, rhi::LoadOp::Clear, rhi::StoreOp::Store);
    if (colorAttachment.IsErr()) {
        ClearPublishedBindings();
        diagnostics_ = {};
        return Result<render::ObjectMaskBindings>::Err(std::move(colorAttachment).TakeError());
    }
    auto depthAttachment =
        builder.SetDepthAttachment(depthResource, rhi::LoadOp::Clear, rhi::StoreOp::Store);
    if (depthAttachment.IsErr()) {
        ClearPublishedBindings();
        diagnostics_ = {};
        return Result<render::ObjectMaskBindings>::Err(std::move(depthAttachment).TakeError());
    }

    publishedBindings_ = render::ObjectMaskBindings{
        .identity = desc.identity,
        .selectionDepth =
            {
                .texture =
                    {
                        .identity = desc.identity,
                        .scope = builder.GetScope(),
                        .resource = depthResource,
                        .extent = desc.extent,
                        .format = kSelectionDepthFormat,
                        .sampleCount = 1,
                    },
                .depthConvention = render::RenderDepthConvention::ZeroToOneLessCompare,
            },
        .selectionClass =
            {
                .identity = desc.identity,
                .scope = builder.GetScope(),
                .resource = classResource,
                .extent = desc.extent,
                .format = kSelectionClassFormat,
                .sampleCount = 1,
            },
        .extent = desc.extent,
        .valid = true,
    };
    return Result<render::ObjectMaskBindings>::Ok(publishedBindings_);
}

void IndexedObjectMaskPass::DestroyPipelines() noexcept {
    if (device_ && pipeline_.IsValid()) {
        device_->DestroyGraphicsPipeline(pipeline_);
    }
    pipeline_.Reset();
    pipelineSelectionDepthFormat_ = rhi::Format::Undefined;
    pipelineSelectionClassFormat_ = rhi::Format::Undefined;
}

void IndexedObjectMaskPass::DestroyResources() noexcept {
    ClearPublishedBindings();
    diagnostics_ = {};
    DestroyPipelines();
    if (device_ && pipelineLayout_.IsValid()) {
        device_->DestroyPipelineLayout(pipelineLayout_);
    }
    pipelineLayout_.Reset();
    if (device_ && fragmentShader_.IsValid()) {
        device_->DestroyShaderModule(fragmentShader_);
    }
    fragmentShader_.Reset();
    if (device_ && vertexShader_.IsValid()) {
        device_->DestroyShaderModule(vertexShader_);
    }
    vertexShader_.Reset();
}

} // namespace duct::render_pipeline_forward
