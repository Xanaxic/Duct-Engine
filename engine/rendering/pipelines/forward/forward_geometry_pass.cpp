#include "engine/rendering/pipelines/forward/forward_geometry_pass.h"

#include "engine/core/error/error_code.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/pipelines/forward/forward_material_bindings.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/mesh_resource.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <string>
#include <utility>

namespace duct::render_pipeline_forward {

auto MakeForwardDrawQueuePipelineState(scene_renderer::RenderQueue queue, rhi::Format depthFormat)
    -> Result<ForwardDrawQueuePipelineState> {
    ForwardDrawQueuePipelineState state;
    state.depthStencil.depthTestEnable = true;
    state.depthStencil.depthCompareOp = rhi::CompareOp::Less;
    state.depthStencil.depthAttachmentFormat = depthFormat;

    switch (queue) {
    case scene_renderer::RenderQueue::Opaque:
    case scene_renderer::RenderQueue::AlphaTest:
        state.depthStencil.depthWriteEnable = true;
        return Result<ForwardDrawQueuePipelineState>::Ok(state);
    case scene_renderer::RenderQueue::Transparent:
        state.depthStencil.depthWriteEnable = false;
        state.colorBlend = rhi::ColorBlendState::AlphaBlend();
        return Result<ForwardDrawQueuePipelineState>::Ok(state);
    case scene_renderer::RenderQueue::ShadowCaster:
        break;
    }

    return Result<ForwardDrawQueuePipelineState>::Err(
        ErrorCode::InvalidData, "Forward geometry pass unsupported render queue for scene color",
        duct::ErrorSubsystem::Rendering);
}

namespace {

[[nodiscard]] auto ToIndexedGeometryCoverage(scene_renderer::RenderQueue queue)
    -> Result<IndexedGeometryCoverage> {
    switch (queue) {
    case scene_renderer::RenderQueue::Opaque:
        return Result<IndexedGeometryCoverage>::Ok(IndexedGeometryCoverage::Opaque);
    case scene_renderer::RenderQueue::AlphaTest:
        return Result<IndexedGeometryCoverage>::Ok(IndexedGeometryCoverage::AlphaTest);
    case scene_renderer::RenderQueue::Transparent:
        return Result<IndexedGeometryCoverage>::Ok(IndexedGeometryCoverage::Transparent);
    case scene_renderer::RenderQueue::ShadowCaster:
        break;
    }
    return Result<IndexedGeometryCoverage>::Err(
        ErrorCode::InvalidData, "Forward geometry pass cannot prepare the ShadowCaster queue",
        duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] auto ComputeTransparentCameraDepth(const scene_renderer::RenderItem& item,
                                                 const math::float4x4& viewMatrix)
    -> Result<float> {
    const auto worldPosition = item.worldFromLocal.GetTranslation();
    const auto viewPosition =
        viewMatrix * math::float4{worldPosition.x, worldPosition.y, worldPosition.z, 1.0F};
    if (!std::isfinite(viewPosition.z)) {
        return Result<float>::Err(ErrorCode::InvalidData,
                                  "Forward transparent sort requires finite camera-space depth",
                                  duct::ErrorSubsystem::Rendering);
    }
    return Result<float>::Ok(viewPosition.z);
}

[[nodiscard]] auto StableTransparentTieLess(const scene_renderer::RenderItem& a,
                                            const scene_renderer::RenderItem& b) noexcept -> bool {
    if (a.sortKey != b.sortKey)
        return a.sortKey < b.sortKey;
    if (a.sourceSceneEntity.hi != b.sourceSceneEntity.hi)
        return a.sourceSceneEntity.hi < b.sourceSceneEntity.hi;
    if (a.sourceSceneEntity.lo != b.sourceSceneEntity.lo)
        return a.sourceSceneEntity.lo < b.sourceSceneEntity.lo;
    if (a.sourceRuntimeEntity.generation != b.sourceRuntimeEntity.generation)
        return a.sourceRuntimeEntity.generation < b.sourceRuntimeEntity.generation;
    if (a.sourceRuntimeEntity.index != b.sourceRuntimeEntity.index)
        return a.sourceRuntimeEntity.index < b.sourceRuntimeEntity.index;
    if (a.meshAssetId.hi != b.meshAssetId.hi)
        return a.meshAssetId.hi < b.meshAssetId.hi;
    if (a.meshAssetId.lo != b.meshAssetId.lo)
        return a.meshAssetId.lo < b.meshAssetId.lo;
    if (a.materialAssetId.hi != b.materialAssetId.hi)
        return a.materialAssetId.hi < b.materialAssetId.hi;
    if (a.materialAssetId.lo != b.materialAssetId.lo)
        return a.materialAssetId.lo < b.materialAssetId.lo;
    if (a.resolvedMesh.generation != b.resolvedMesh.generation)
        return a.resolvedMesh.generation < b.resolvedMesh.generation;
    if (a.resolvedMesh.index != b.resolvedMesh.index)
        return a.resolvedMesh.index < b.resolvedMesh.index;
    if (a.resolvedMaterial.generation != b.resolvedMaterial.generation)
        return a.resolvedMaterial.generation < b.resolvedMaterial.generation;
    if (a.resolvedMaterial.index != b.resolvedMaterial.index)
        return a.resolvedMaterial.index < b.resolvedMaterial.index;
    if (a.submeshIndex != b.submeshIndex)
        return a.submeshIndex < b.submeshIndex;
    if (a.materialSlot != b.materialSlot)
        return a.materialSlot < b.materialSlot;
    if (a.firstIndex != b.firstIndex)
        return a.firstIndex < b.firstIndex;
    return a.indexCount < b.indexCount;
}

} // namespace

auto ForwardGeometryPass::DrawCommands(rhi::RHICommandList& commandList,
                                       rhi::PipelineHandle pipelineLayout,
                                       std::span<const DrawCommand> draws) -> Result<void> {
    for (const auto& draw : draws) {
        auto vbSet = commandList.SetVertexBuffer(draw.vertexBuffer);
        if (vbSet.IsErr()) {
            return vbSet;
        }
        auto ibSet = commandList.SetIndexBuffer(draw.indexBuffer);
        if (ibSet.IsErr()) {
            return ibSet;
        }
        auto matBind = commandList.SetBindGroup(1, pipelineLayout, draw.materialBindGroup);
        if (matBind.IsErr()) {
            return matBind;
        }
        auto modelSpan = std::as_bytes(std::span{&draw.model, 1});
        auto pcResult =
            commandList.PushConstants(pipelineLayout, rhi::ShaderStageMask::Vertex, 0, modelSpan);
        if (pcResult.IsErr()) {
            return pcResult;
        }
        auto drawResult =
            commandList.DrawIndexed(draw.indexCount, 1, draw.firstIndex, draw.vertexOffset);
        if (drawResult.IsErr()) {
            return drawResult;
        }
    }
    return Result<void>::Ok();
}

auto SortForwardTransparentRenderItems(std::span<const scene_renderer::RenderItem> items,
                                       const math::float4x4& viewMatrix)
    -> Result<std::vector<std::size_t>> {
    std::vector<float> depths;
    depths.reserve(items.size());
    for (const auto& item : items) {
        if (item.queue != scene_renderer::RenderQueue::Transparent) {
            return Result<std::vector<std::size_t>>::Err(
                ErrorCode::InvalidData,
                "Forward transparent sort received a non-transparent RenderItem",
                duct::ErrorSubsystem::Rendering);
        }
        auto depth = ComputeTransparentCameraDepth(item, viewMatrix);
        if (depth.IsErr()) {
            return Result<std::vector<std::size_t>>::Err(std::move(depth).TakeError());
        }
        depths.push_back(depth.Unwrap());
    }

    std::vector<std::size_t> order(items.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](std::size_t lhs, std::size_t rhs) {
        const float lhsDepth = depths[lhs];
        const float rhsDepth = depths[rhs];
        if (lhsDepth != rhsDepth) {
            // Duct view space looks down -Z; more negative camera-space Z is farther away.
            return lhsDepth < rhsDepth;
        }
        return StableTransparentTieLess(items[lhs], items[rhs]);
    });
    return Result<std::vector<std::size_t>>::Ok(std::move(order));
}

auto ForwardGeometryPass::Create(rhi::RHIDevice& device, const shader::ShaderPackage& vertexPackage,
                                 const shader::ShaderPackage& fragmentPackage,
                                 rhi::BindGroupLayoutHandle frameLayout,
                                 rhi::BindGroupLayoutHandle materialLayout,
                                 rhi::BindGroupLayoutHandle environmentLayout,
                                 rhi::Format colorFormat, rhi::Format depthFormat,
                                 std::span<const shader::ShaderPushConstantRange> pushConstants)
    -> Result<std::unique_ptr<ForwardGeometryPass>> {
    auto pass = std::unique_ptr<ForwardGeometryPass>(new ForwardGeometryPass());
    pass->device_ = &device;

    auto failError = [&device, &pass](Error error) -> Result<std::unique_ptr<ForwardGeometryPass>> {
        device.WaitIdle();
        pass.reset();
        return Result<std::unique_ptr<ForwardGeometryPass>>::Err(std::move(error));
    };

    auto vertexResult = LoadForwardShaderModule(device, vertexPackage, "scene_vert");
    if (vertexResult.IsErr()) {
        return failError(std::move(vertexResult).TakeError());
    }
    pass->vertexShader_ = vertexResult.Unwrap();
    auto fragmentResult = LoadForwardShaderModule(device, fragmentPackage, "scene_frag");
    if (fragmentResult.IsErr()) {
        return failError(std::move(fragmentResult).TakeError());
    }
    pass->fragmentShader_ = fragmentResult.Unwrap();

    std::array<rhi::BindGroupLayoutHandle, 3> bindGroupLayouts{frameLayout, materialLayout,
                                                               environmentLayout};
    std::vector<rhi::PushConstantRange> pushConstantRanges;
    pushConstantRanges.reserve(pushConstants.size());
    for (const shader::ShaderPushConstantRange& range : pushConstants) {
        pushConstantRanges.push_back(rhi::PushConstantRange{
            .stages = range.stages,
            .offset = range.offset,
            .size = range.size,
        });
    }

    rhi::PipelineLayoutDesc layoutDesc;
    layoutDesc.bindGroupLayouts = bindGroupLayouts;
    layoutDesc.pushConstantRanges = pushConstantRanges;
    layoutDesc.debugName = "scene_renderer_layout";
    auto layoutResult = device.CreatePipelineLayout(layoutDesc);
    if (layoutResult.IsErr()) {
        return failError(std::move(layoutResult).TakeError());
    }
    pass->pipelineLayout_ = layoutResult.Unwrap();

    std::array<rhi::VertexAttributeDesc, 4> attrs{{
        {.location = 0, .format = rhi::VertexFormat::Float32x3, .offset = 0},
        {.location = 1, .format = rhi::VertexFormat::Float32x3, .offset = 12},
        {.location = 2, .format = rhi::VertexFormat::Float32x2, .offset = 24},
        {.location = 3, .format = rhi::VertexFormat::Float32x4, .offset = 32},
    }};
    rhi::VertexBufferLayoutDesc vbLayout{
        .binding = 0,
        .stride = static_cast<std::uint32_t>(sizeof(resource::StaticMeshVertex)),
        .attributes = std::span<const rhi::VertexAttributeDesc>(attrs),
    };
    rhi::GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = pass->vertexShader_;
    pipelineDesc.fragmentShader = pass->fragmentShader_;
    pipelineDesc.pipelineLayout = pass->pipelineLayout_;
    pipelineDesc.colorAttachmentFormat = colorFormat;
    pipelineDesc.topology = rhi::PrimitiveTopology::TriangleList;
    pipelineDesc.vertexBuffers = std::span<const rhi::VertexBufferLayoutDesc>(&vbLayout, 1);
    auto opaquePipelineState =
        MakeForwardDrawQueuePipelineState(scene_renderer::RenderQueue::Opaque, depthFormat);
    if (opaquePipelineState.IsErr()) {
        return failError(std::move(opaquePipelineState).TakeError());
    }
    pipelineDesc.depthStencil = opaquePipelineState.Unwrap().depthStencil;
    pipelineDesc.colorBlend = opaquePipelineState.Unwrap().colorBlend;
    pipelineDesc.debugName = "scene_renderer_pipeline";

    auto pipelineResult = device.CreateGraphicsPipeline(pipelineDesc);
    if (pipelineResult.IsErr()) {
        return failError(std::move(pipelineResult).TakeError());
    }
    pass->opaquePipeline_ = pipelineResult.Unwrap();

    rhi::GraphicsPipelineDesc transparentPipelineDesc = pipelineDesc;
    auto transparentPipelineState =
        MakeForwardDrawQueuePipelineState(scene_renderer::RenderQueue::Transparent, depthFormat);
    if (transparentPipelineState.IsErr()) {
        return failError(std::move(transparentPipelineState).TakeError());
    }
    transparentPipelineDesc.depthStencil = transparentPipelineState.Unwrap().depthStencil;
    transparentPipelineDesc.colorBlend = transparentPipelineState.Unwrap().colorBlend;
    transparentPipelineDesc.debugName = "scene_renderer_transparent_pipeline";

    auto transparentPipelineResult = device.CreateGraphicsPipeline(transparentPipelineDesc);
    if (transparentPipelineResult.IsErr()) {
        return failError(std::move(transparentPipelineResult).TakeError());
    }
    pass->transparentPipeline_ = transparentPipelineResult.Unwrap();
    return Result<std::unique_ptr<ForwardGeometryPass>>::Ok(std::move(pass));
}

ForwardGeometryPass::~ForwardGeometryPass() {
    Destroy();
}

void ForwardGeometryPass::Destroy() noexcept {
    if (device_ == nullptr) {
        return;
    }
    device_->DestroyGraphicsPipeline(transparentPipeline_);
    transparentPipeline_.Reset();
    device_->DestroyGraphicsPipeline(opaquePipeline_);
    opaquePipeline_.Reset();
    device_->DestroyPipelineLayout(pipelineLayout_);
    pipelineLayout_.Reset();
    device_->DestroyShaderModule(fragmentShader_);
    fragmentShader_.Reset();
    device_->DestroyShaderModule(vertexShader_);
    vertexShader_.Reset();
    device_ = nullptr;
}

void ForwardGeometryPass::InvalidatePreparedDraws() noexcept {
    opaqueDrawCommands_.clear();
    alphaTestDrawCommands_.clear();
    transparentDrawCommands_.clear();
    preparedGeometry_.clear();
}

auto ForwardGeometryPass::Prepare(std::span<const scene_renderer::RenderItem> items,
                                  const math::float4x4& viewMatrix, resource::AssetRegistry& assets,
                                  resource::ResourceRegistry& resources,
                                  render_residency::RenderResidencyManager& residency,
                                  ForwardPipelineFrameDiagnostics& diagnostics,
                                  render_residency::RenderResidencyUploadTransaction* upload)
    -> Result<void> {
    InvalidatePreparedDraws();
    if (items.empty()) {
        return Result<void>::Ok();
    }

    auto fallbacksResult = CreateForwardStandardPbrFallbackTextures(residency, upload);
    if (fallbacksResult.IsErr()) {
        return Result<void>::Err(std::move(fallbacksResult).TakeError());
    }
    const auto fallbacks = fallbacksResult.Unwrap();

    opaqueDrawCommands_.reserve(items.size());
    alphaTestDrawCommands_.reserve(items.size());
    transparentDrawCommands_.reserve(items.size());
    preparedGeometry_.reserve(items.size());
    std::vector<scene_renderer::RenderItem> transparentItems;
    transparentItems.reserve(items.size());

    auto appendItem = [&](const scene_renderer::RenderItem& item,
                          std::vector<DrawCommand>& outCommands) -> Result<void> {
        if (item.kind != scene_renderer::RenderItemKind::StaticMesh) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Forward geometry pass only supports static mesh RenderItems",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (item.visibility != scene_renderer::VisibilityClassification::Visible) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Forward geometry pass received a non-visible RenderItem",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (item.resolvedMesh.IsNull()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Forward geometry pass RenderItem is missing resolvedMesh",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (item.indexCount == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Forward geometry pass RenderItem has zero indexCount",
                                     duct::ErrorSubsystem::Rendering);
        }

        auto meshResult = resources.Get<resource::MeshResource>(item.resolvedMesh);
        if (meshResult.IsErr()) {
            return duct::PropagateError(std::move(meshResult).TakeError(),
                                        "Forward mesh lookup failed for RenderItem");
        }
        const auto& mesh = meshResult.Unwrap().get();
        auto meshGpuResult = residency.GetOrUploadMesh(item.resolvedMesh, mesh, upload);
        if (meshGpuResult.IsErr()) {
            return duct::PropagateError(std::move(meshGpuResult).TakeError(),
                                        "Forward mesh GPU upload failed for RenderItem");
        }
        const auto& meshGpu = meshGpuResult.Unwrap().get();

        auto materialResult = ResolveForwardItemMaterial(assets, resources, residency, diagnostics,
                                                         item, fallbacks, upload);
        if (materialResult.IsErr()) {
            return Result<void>::Err(std::move(materialResult).TakeError());
        }
        const auto* material = materialResult.Unwrap();

        outCommands.push_back(DrawCommand{
            .vertexBuffer = meshGpu.vertexBuffer,
            .indexBuffer = meshGpu.indexBuffer,
            .firstIndex = item.firstIndex,
            .indexCount = item.indexCount,
            .vertexOffset = 0,
            .model = item.worldFromLocal,
            .materialBindGroup = material->bindGroup,
        });
        auto coverage = ToIndexedGeometryCoverage(item.queue);
        if (coverage.IsErr()) {
            return Result<void>::Err(std::move(coverage).TakeError());
        }
        preparedGeometry_.push_back(IndexedGeometryRecord{
            .sourceSceneEntity = item.sourceSceneEntity,
            .kind = IndexedGeometryKind::StaticMesh,
            .coverage = coverage.Unwrap(),
            .vertexBuffer = meshGpu.vertexBuffer,
            .indexBuffer = meshGpu.indexBuffer,
            .firstIndex = item.firstIndex,
            .indexCount = item.indexCount,
            .vertexOffset = 0,
            .worldFromLocal = item.worldFromLocal,
        });
        return Result<void>::Ok();
    };

    for (const auto& item : items) {
        switch (item.queue) {
        case scene_renderer::RenderQueue::Opaque: {
            auto appendResult = appendItem(item, opaqueDrawCommands_);
            if (appendResult.IsErr()) {
                return appendResult;
            }
            break;
        }
        case scene_renderer::RenderQueue::AlphaTest: {
            auto appendResult = appendItem(item, alphaTestDrawCommands_);
            if (appendResult.IsErr()) {
                return appendResult;
            }
            break;
        }
        case scene_renderer::RenderQueue::Transparent:
            transparentItems.push_back(item);
            break;
        case scene_renderer::RenderQueue::ShadowCaster:
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Forward geometry pass received ShadowCaster item in scene color path",
                duct::ErrorSubsystem::Rendering);
        }
    }

    if (!transparentItems.empty()) {
        auto sortOrder = SortForwardTransparentRenderItems(transparentItems, viewMatrix);
        if (sortOrder.IsErr()) {
            return Result<void>::Err(std::move(sortOrder).TakeError());
        }
        for (const auto itemIndex : sortOrder.Unwrap()) {
            auto appendResult = appendItem(transparentItems[itemIndex], transparentDrawCommands_);
            if (appendResult.IsErr()) {
                return appendResult;
            }
        }
    }

    return Result<void>::Ok();
}

auto ForwardGeometryPass::RecordOpaqueAndAlphaTest(rhi::RHICommandList& commandList,
                                                   rhi::BindGroupHandle frameBindGroup,
                                                   rhi::BindGroupHandle environmentBindGroup)
    -> Result<void> {
    auto frameBind = commandList.SetBindGroup(0, pipelineLayout_, frameBindGroup);
    if (frameBind.IsErr()) {
        return frameBind;
    }
    auto environmentBind = commandList.SetBindGroup(2, pipelineLayout_, environmentBindGroup);
    if (environmentBind.IsErr()) {
        return environmentBind;
    }
    auto pipelineSet = commandList.SetPipeline(opaquePipeline_);
    if (pipelineSet.IsErr()) {
        return pipelineSet;
    }
    auto opaqueDraw = DrawCommands(commandList, pipelineLayout_, opaqueDrawCommands_);
    if (opaqueDraw.IsErr()) {
        return opaqueDraw;
    }
    return DrawCommands(commandList, pipelineLayout_, alphaTestDrawCommands_);
}

auto ForwardGeometryPass::RecordTransparent(rhi::RHICommandList& commandList,
                                            rhi::BindGroupHandle frameBindGroup,
                                            rhi::BindGroupHandle environmentBindGroup)
    -> Result<void> {
    auto frameBind = commandList.SetBindGroup(0, pipelineLayout_, frameBindGroup);
    if (frameBind.IsErr()) {
        return frameBind;
    }
    auto environmentBind = commandList.SetBindGroup(2, pipelineLayout_, environmentBindGroup);
    if (environmentBind.IsErr()) {
        return environmentBind;
    }
    auto pipelineSet = commandList.SetPipeline(transparentPipeline_);
    if (pipelineSet.IsErr()) {
        return pipelineSet;
    }
    return DrawCommands(commandList, pipelineLayout_, transparentDrawCommands_);
}

} // namespace duct::render_pipeline_forward
