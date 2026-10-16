#include "engine/rendering/pipelines/forward/forward_geometry_pass.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/pipelines/forward/forward_material_bindings.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/mesh_resource.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <string>
#include <type_traits>
#include <utility>

namespace duct::render_pipeline_forward {

auto MakeDrawQueuePipelineState(scene_renderer::RenderQueue queue, rhi::Format depthFormat)
    -> Result<DrawQueuePipelineState> {
    DrawQueuePipelineState state;
    state.depthStencil.depthTestEnable = true;
    state.depthStencil.depthCompareOp = rhi::CompareOp::Less;
    state.depthStencil.depthAttachmentFormat = depthFormat;

    switch (queue) {
    case scene_renderer::RenderQueue::Opaque:
    case scene_renderer::RenderQueue::AlphaTest:
        state.depthStencil.depthWriteEnable = true;
        return Result<DrawQueuePipelineState>::Ok(state);
    case scene_renderer::RenderQueue::Transparent:
        state.depthStencil.depthWriteEnable = false;
        state.colorBlend = rhi::ColorBlendState::AlphaBlend();
        return Result<DrawQueuePipelineState>::Ok(state);
    case scene_renderer::RenderQueue::ShadowCaster:
        break;
    }

    return Result<DrawQueuePipelineState>::Err(
        ErrorCode::InvalidData, "Forward geometry pass unsupported render queue for scene color",
        duct::ErrorSubsystem::Rendering);
}

namespace {

struct WireframePushConstants {
    math::float4x4 model;
    math::float4 color;
};

static_assert(sizeof(WireframePushConstants) == 80);
static_assert(offsetof(WireframePushConstants, color) == 64);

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

auto GeometryPass::DrawCommands(rhi::CommandList& commandList, rhi::PipelineHandle pipelineLayout,
                                std::span<const DrawCommand> draws, const ViewShading& shading,
                                rhi::BindGroupHandle frameBindGroup,
                                rhi::BindGroupHandle environmentBindGroup) -> Result<void> {
    return std::visit(
        [&](const auto& mode) -> Result<void> {
            using Shading = std::decay_t<decltype(mode)>;
            rhi::PipelineHandle boundPipeline{};
            for (const auto& draw : draws) {
                if constexpr (std::is_same_v<Shading, ViewLitShading>) {
                    if (boundPipeline != draw.pipeline) {
                        DUCT_TRY(commandList.SetPipeline(draw.pipeline));
                        DUCT_TRY(commandList.SetBindGroup(0, pipelineLayout, frameBindGroup));
                        DUCT_TRY(commandList.SetBindGroup(2, pipelineLayout, environmentBindGroup));
                        boundPipeline = draw.pipeline;
                    }
                }
                DUCT_TRY(commandList.SetVertexBuffer(draw.vertexBuffer));
                DUCT_TRY(commandList.SetIndexBuffer(draw.indexBuffer));
                if constexpr (std::is_same_v<Shading, ViewLitShading>) {
                    DUCT_TRY(commandList.SetBindGroup(1, pipelineLayout, draw.materialBindGroup));
                    DUCT_TRY(commandList.PushConstants(pipelineLayout, rhi::ShaderStageMask::Vertex,
                                                       0,
                                                       std::as_bytes(std::span{&draw.model, 1})));
                } else {
                    const WireframePushConstants push{draw.model, mode.color};
                    DUCT_TRY(commandList.PushConstants(pipelineLayout,
                                                       rhi::ShaderStageMask::Vertex |
                                                           rhi::ShaderStageMask::Fragment,
                                                       0, std::as_bytes(std::span{&push, 1})));
                }
                DUCT_TRY(commandList.DrawIndexed(draw.indexCount, 1, draw.firstIndex,
                                                 draw.vertexOffset));
            }
            return Result<void>::Ok();
        },
        shading);
}

auto SortTransparentRenderItems(std::span<const scene_renderer::RenderItem> items,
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

auto GeometryPass::Create(rhi::Device& device, const shader::Package& vertexPackage,
                          const shader::Package& fragmentPackage,
                          rhi::BindGroupLayoutHandle frameLayout,
                          rhi::BindGroupLayoutHandle materialLayout,
                          rhi::BindGroupLayoutHandle environmentLayout, rhi::Format colorFormat,
                          rhi::Format depthFormat,
                          std::span<const shader::PushConstantRange> pushConstants,
                          const shader::Library& shaderLibrary)
    -> Result<std::unique_ptr<GeometryPass>> {
    auto pass = std::unique_ptr<GeometryPass>(new GeometryPass());
    pass->device_ = &device;

    auto failError = [&device, &pass](Error error) -> Result<std::unique_ptr<GeometryPass>> {
        device.WaitIdle();
        pass.reset();
        return Result<std::unique_ptr<GeometryPass>>::Err(std::move(error));
    };

    auto vertexResult = LoadShaderModule(device, vertexPackage, "scene_vert");
    if (vertexResult.IsErr()) {
        return failError(std::move(vertexResult).TakeError());
    }
    pass->vertexShader_ = vertexResult.Unwrap();
    auto fragmentResult = LoadShaderModule(device, fragmentPackage, "scene_frag");
    if (fragmentResult.IsErr()) {
        return failError(std::move(fragmentResult).TakeError());
    }
    pass->fragmentShader_ = fragmentResult.Unwrap();

    std::array<rhi::BindGroupLayoutHandle, 3> bindGroupLayouts{frameLayout, materialLayout,
                                                               environmentLayout};
    std::vector<rhi::PushConstantRange> pushConstantRanges;
    pushConstantRanges.reserve(pushConstants.size());
    for (const shader::PushConstantRange& range : pushConstants) {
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
    pass->colorFormat_ = colorFormat;
    pass->depthFormat_ = depthFormat;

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
        MakeDrawQueuePipelineState(scene_renderer::RenderQueue::Opaque, depthFormat);
    if (opaquePipelineState.IsErr()) {
        return failError(std::move(opaquePipelineState).TakeError());
    }
    pipelineDesc.depthStencil = opaquePipelineState.Unwrap().depthStencil;
    pipelineDesc.colorBlend = opaquePipelineState.Unwrap().colorBlend;
    pipelineDesc.debugName = "scene_renderer_pipeline";

    if (device.GetFeatureProfile().supportsWireframeFill) {
        auto wireframe = pass->CreateWireframe(shaderLibrary, frameLayout, pipelineDesc);
        if (wireframe.IsErr()) {
            return failError(std::move(wireframe).TakeError());
        }
    }
    return Result<std::unique_ptr<GeometryPass>>::Ok(std::move(pass));
}

auto GeometryPass::GetOrCreatePipeline(scene_renderer::RenderQueue queue, bool doubleSided,
                                       const math::float4x4& model) -> Result<rhi::PipelineHandle> {
    const float determinant =
        model.m[0][0] * (model.m[1][1] * model.m[2][2] - model.m[1][2] * model.m[2][1]) -
        model.m[0][1] * (model.m[1][0] * model.m[2][2] - model.m[1][2] * model.m[2][0]) +
        model.m[0][2] * (model.m[1][0] * model.m[2][1] - model.m[1][1] * model.m[2][0]);
    const bool reflected = determinant < 0.0F;
    const bool transparent = queue == scene_renderer::RenderQueue::Transparent;
    const std::size_t index =
        (transparent ? 4U : 0U) | (doubleSided ? 2U : 0U) | (reflected ? 1U : 0U);
    if (pipelines_[index].IsValid()) {
        return Result<rhi::PipelineHandle>::Ok(pipelines_[index]);
    }
    const std::array<rhi::VertexAttributeDesc, 4> attributes{{
        {.location = 0, .format = rhi::VertexFormat::Float32x3, .offset = 0},
        {.location = 1, .format = rhi::VertexFormat::Float32x3, .offset = 12},
        {.location = 2, .format = rhi::VertexFormat::Float32x2, .offset = 24},
        {.location = 3, .format = rhi::VertexFormat::Float32x4, .offset = 32},
    }};
    const rhi::VertexBufferLayoutDesc vertices{
        .binding = 0, .stride = sizeof(resource::StaticMeshVertex), .attributes = attributes};
    DUCT_TRY_ASSIGN(auto state, MakeDrawQueuePipelineState(queue, depthFormat_));
    rhi::GraphicsPipelineDesc desc;
    desc.vertexShader = vertexShader_;
    desc.fragmentShader = fragmentShader_;
    desc.pipelineLayout = pipelineLayout_;
    desc.vertexBuffers = std::span{&vertices, 1};
    desc.colorAttachmentFormat = colorFormat_;
    desc.depthStencil = state.depthStencil;
    desc.colorBlend = state.colorBlend;
    desc.cullMode = doubleSided ? rhi::CullMode::None : rhi::CullMode::Back;
    desc.frontFace = reflected ? rhi::FrontFace::Clockwise : rhi::FrontFace::CounterClockwise;
    desc.debugName = "forward_material_pipeline";
    DUCT_TRY_ASSIGN(pipelines_[index], device_->CreateGraphicsPipeline(desc));
    return Result<rhi::PipelineHandle>::Ok(pipelines_[index]);
}

auto GeometryPass::CreateWireframe(const shader::Library& shaderLibrary,
                                   rhi::BindGroupLayoutHandle frameLayout,
                                   const rhi::GraphicsPipelineDesc& opaqueDesc) -> Result<void> {
    const shader::VariantKey key{
        .shader = {"scene_renderer.wireframe"}, .variant = "default", .entryPoint = {"main"}};
    DUCT_TRY_ASSIGN(auto vertex, shaderLibrary.FindVariantStage(key, shader::Stage::Vertex,
                                                                device_->GetBackend()));
    DUCT_TRY_ASSIGN(auto fragment, shaderLibrary.FindVariantStage(key, shader::Stage::Fragment,
                                                                  device_->GetBackend()));
    DUCT_TRY_ASSIGN(wireframeVertexShader_, LoadShaderModule(*device_, vertex, "wireframe_vert"));
    DUCT_TRY_ASSIGN(wireframeFragmentShader_,
                    LoadShaderModule(*device_, fragment, "wireframe_frag"));
    shader::Reflection reflection;
    MergeShaderReflection(reflection, vertex.reflection);
    MergeShaderReflection(reflection, fragment.reflection);
    const auto layout = shader::BuildPipelineLayoutDescriptor(reflection);
    const auto compatibility = shader::ValidatePipelineLayoutCompatibility(reflection, layout);
    if (!compatibility.compatible) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Forward wireframe reflection/layout mismatch: " +
                                     compatibility.diagnostics.front(),
                                 duct::ErrorSubsystem::Rendering);
    }
    std::vector<rhi::PushConstantRange> ranges;
    for (const auto& range : layout.pushConstants) {
        ranges.push_back({.stages = range.stages, .offset = range.offset, .size = range.size});
    }
    DUCT_TRY_ASSIGN(wireframeLayout_,
                    device_->CreatePipelineLayout({.bindGroupLayouts = std::span{&frameLayout, 1},
                                                   .pushConstantRanges = ranges,
                                                   .debugName = "wireframe_layout"}));
    auto desc = opaqueDesc;
    desc.vertexShader = wireframeVertexShader_;
    desc.fragmentShader = wireframeFragmentShader_;
    desc.pipelineLayout = wireframeLayout_;
    desc.fillMode = rhi::FillMode::Wireframe;
    desc.debugName = "wireframe_pipeline";
    DUCT_TRY_ASSIGN(wireframePipeline_, device_->CreateGraphicsPipeline(desc));
    return Result<void>::Ok();
}

GeometryPass::~GeometryPass() {
    Destroy();
}

void GeometryPass::Destroy() noexcept {
    if (device_ == nullptr) {
        return;
    }
    device_->DestroyGraphicsPipeline(wireframePipeline_);
    wireframePipeline_.Reset();
    device_->DestroyPipelineLayout(wireframeLayout_);
    wireframeLayout_.Reset();
    device_->DestroyShaderModule(wireframeFragmentShader_);
    wireframeFragmentShader_.Reset();
    device_->DestroyShaderModule(wireframeVertexShader_);
    wireframeVertexShader_.Reset();
    for (auto& pipeline : pipelines_) {
        device_->DestroyGraphicsPipeline(pipeline);
        pipeline.Reset();
    }
    device_->DestroyPipelineLayout(pipelineLayout_);
    pipelineLayout_.Reset();
    device_->DestroyShaderModule(fragmentShader_);
    fragmentShader_.Reset();
    device_->DestroyShaderModule(vertexShader_);
    vertexShader_.Reset();
    device_ = nullptr;
}

auto GeometryPass::Prepare(GeometryDraws& draws, std::span<const scene_renderer::RenderItem> items,
                           const math::float4x4& viewMatrix, resource::AssetRegistry& assets,
                           resource::Registry& resources, render_residency::Manager& residency,
                           PipelineFrameDiagnostics& diagnostics,
                           render_residency::UploadTransaction* upload) -> Result<void> {
    draws.opaque.clear();
    draws.alphaTest.clear();
    draws.transparent.clear();
    draws.geometry.clear();
    if (items.empty()) {
        return Result<void>::Ok();
    }

    auto fallbacksResult = CreateStandardPBRFallbackTextures(residency, upload);
    if (fallbacksResult.IsErr()) {
        return Result<void>::Err(std::move(fallbacksResult).TakeError());
    }
    const auto fallbacks = fallbacksResult.Unwrap();

    draws.opaque.reserve(items.size());
    draws.alphaTest.reserve(items.size());
    draws.transparent.reserve(items.size());
    draws.geometry.reserve(items.size());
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

        auto materialResult =
            ResolveItemMaterial(assets, resources, residency, diagnostics, item, fallbacks, upload);
        if (materialResult.IsErr()) {
            return Result<void>::Err(std::move(materialResult).TakeError());
        }
        const auto* material = materialResult.Unwrap();

        DUCT_TRY_ASSIGN(auto pipeline, GetOrCreatePipeline(item.queue, material->doubleSided,
                                                           item.worldFromLocal));
        outCommands.push_back(DrawCommand{
            .vertexBuffer = meshGpu.vertexBuffer,
            .indexBuffer = meshGpu.indexBuffer,
            .firstIndex = item.firstIndex,
            .indexCount = item.indexCount,
            .vertexOffset = 0,
            .model = item.worldFromLocal,
            .materialBindGroup = material->bindGroup,
            .pipeline = pipeline,
        });
        auto coverage = ToIndexedGeometryCoverage(item.queue);
        if (coverage.IsErr()) {
            return Result<void>::Err(std::move(coverage).TakeError());
        }
        draws.geometry.push_back(IndexedGeometryRecord{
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
            auto appendResult = appendItem(item, draws.opaque);
            if (appendResult.IsErr()) {
                return appendResult;
            }
            break;
        }
        case scene_renderer::RenderQueue::AlphaTest: {
            auto appendResult = appendItem(item, draws.alphaTest);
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
        auto sortOrder = SortTransparentRenderItems(transparentItems, viewMatrix);
        if (sortOrder.IsErr()) {
            return Result<void>::Err(std::move(sortOrder).TakeError());
        }
        for (const auto itemIndex : sortOrder.Unwrap()) {
            auto appendResult = appendItem(transparentItems[itemIndex], draws.transparent);
            if (appendResult.IsErr()) {
                return appendResult;
            }
        }
    }

    return Result<void>::Ok();
}

auto GeometryPass::RecordOpaqueAndAlphaTest(rhi::CommandList& commandList,
                                            const GeometryDraws& draws,
                                            rhi::BindGroupHandle frameBindGroup,
                                            rhi::BindGroupHandle environmentBindGroup)
    -> Result<void> {
    DUCT_TRY(DrawCommands(commandList, pipelineLayout_, draws.opaque, ViewLitShading{},
                          frameBindGroup, environmentBindGroup));
    return DrawCommands(commandList, pipelineLayout_, draws.alphaTest, ViewLitShading{},
                        frameBindGroup, environmentBindGroup);
}

auto GeometryPass::RecordWireframe(rhi::CommandList& commandList, const GeometryDraws& draws,
                                   rhi::BindGroupHandle frameBindGroup, const math::float4& color)
    -> Result<void> {
    if (!wireframePipeline_.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, "wireframe fill is not supported",
                                 duct::ErrorSubsystem::Rendering);
    }
    DUCT_TRY(commandList.SetPipeline(wireframePipeline_));
    DUCT_TRY(commandList.SetBindGroup(0, wireframeLayout_, frameBindGroup));
    for (const auto* queue : {&draws.opaque, &draws.alphaTest, &draws.transparent}) {
        DUCT_TRY(DrawCommands(commandList, wireframeLayout_, *queue, ViewWireframeShading{color},
                              frameBindGroup, {}));
    }
    return Result<void>::Ok();
}

auto GeometryPass::RecordTransparent(rhi::CommandList& commandList, const GeometryDraws& draws,
                                     rhi::BindGroupHandle frameBindGroup,
                                     rhi::BindGroupHandle environmentBindGroup) -> Result<void> {
    return DrawCommands(commandList, pipelineLayout_, draws.transparent, ViewLitShading{},
                        frameBindGroup, environmentBindGroup);
}

} // namespace duct::render_pipeline_forward
