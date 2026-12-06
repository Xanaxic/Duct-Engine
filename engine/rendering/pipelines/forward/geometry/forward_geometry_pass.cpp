#include "engine/rendering/pipelines/forward/forward_geometry_pass.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/pipelines/forward/forward_frame_target_manager.h"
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
#include <unordered_map>
#include <utility>

namespace duct::render_pipeline_forward {

auto MaterialSelectorInput(std::uint32_t location) -> rhi::VertexBufferLayoutDesc {
    static constexpr std::array attributes{
        rhi::VertexAttributeDesc{.location = 4,
                                 .format = rhi::VertexFormat::UInt32,
                                 .semanticName = "TEXCOORD",
                                 .semanticIndex = 3},
        rhi::VertexAttributeDesc{.location = 7,
                                 .format = rhi::VertexFormat::UInt32,
                                 .semanticName = "TEXCOORD",
                                 .semanticIndex = 3}};
    return {.binding = 2,
            .stride = sizeof(std::uint32_t),
            .attributes = {&attributes[location == 7], 1},
            .stepMode = rhi::VertexStepMode::PerInstance};
}

auto BindMaterialSelector(rhi::CommandList& commands, rhi::BufferHandle selector,
                          const DrawCommand& draw) -> Result<void> {
    if (!draw.indexedMaterial.IsValid() || !selector.IsValid())
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Forward draw requires an indexed material selector",
                                 ErrorSubsystem::Rendering);
    const auto index = draw.indexedMaterial.index +
                       (draw.useMaterialBias ? gpu_runtime::MaterialRowHandle::kCapacity : 0U);
    return commands.SetVertexBufferAt(2, selector, std::uint64_t{index} * sizeof(std::uint32_t));
}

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

static constexpr std::array<rhi::VertexAttributeDesc, 6> kStaticVertexAttributes{{
    {.location = 0, .format = rhi::VertexFormat::Float32x3, .offset = 0},
    {.location = 1, .format = rhi::VertexFormat::Float32x3, .offset = 12},
    {.location = 2, .format = rhi::VertexFormat::Float32x2, .offset = 24},
    {.location = 3, .format = rhi::VertexFormat::Float32x4, .offset = 32},
    {.location = 4, .format = rhi::VertexFormat::Float32x2, .offset = 48},
    {.location = 5, .format = rhi::VertexFormat::Float32x4, .offset = 56},
}};

[[nodiscard]] auto IsReflectedTransform(const math::float4x4& model) noexcept -> bool {
    const float determinant =
        model.m[0][0] * (model.m[1][1] * model.m[2][2] - model.m[1][2] * model.m[2][1]) -
        model.m[0][1] * (model.m[1][0] * model.m[2][2] - model.m[1][2] * model.m[2][0]) +
        model.m[0][2] * (model.m[1][0] * model.m[2][1] - model.m[1][1] * model.m[2][0]);
    return determinant < 0.0F;
}

struct WireframePushConstants {
    math::float4x4 model;
    math::float4 color;
};

// Keep the 16 DWORD model root range. Affine rows carry the model and a separate
// typed draw parameter carries the page grid; the FP32 rectangle comes from IA slot 1.
struct LightmappedPushConstants {
    std::array<math::float4, 3> affineRows;
    std::array<std::uint32_t, 4> pageGrid;
};
static_assert(sizeof(LightmappedPushConstants) == 64);
static_assert(offsetof(LightmappedPushConstants, pageGrid) == 48);

static_assert(sizeof(WireframePushConstants) == 80);
static_assert(offsetof(WireframePushConstants, color) == 64);

[[nodiscard]] auto PushModel(rhi::CommandList& commands, rhi::PipelineHandle layout,
                             const DrawCommand& draw, const ForwardLightmapBinding* lightmap)
    -> Result<void> {
    if (lightmap) {
        const auto* surface = draw.lightmap ? &*draw.lightmap : nullptr;
        DUCT_TRY(BindLightmapRect(commands, *lightmap, surface));
        const auto& m = draw.model.m;
        const LightmappedPushConstants push{
            {{{m[0][0], m[1][0], m[2][0], m[3][0]},
              {m[0][1], m[1][1], m[2][1], m[3][1]},
              {m[0][2], m[1][2], m[2][2], m[3][2]}}},
            surface ? std::array{surface->pageIndex, surface->tilesX, surface->tilesY, 1U}
                    : std::array{0U, 1U, 1U, 0U}};
        return commands.PushConstants(layout, rhi::ShaderStageMask::Vertex, 0,
                                      std::as_bytes(std::span{&push, 1}));
    }
    return commands.PushConstants(layout, rhi::ShaderStageMask::Vertex, 0,
                                  std::as_bytes(std::span{&draw.model, 1}));
}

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
    const auto center = item.localBoundsCenter;
    const auto worldPosition =
        item.worldFromLocal * math::float4{center.x, center.y, center.z, 1.0F};
    const auto viewPosition = viewMatrix * worldPosition;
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
                                rhi::BindGroupHandle environmentBindGroup,
                                rhi::BindGroupHandle shadowBindGroup,
                                const ForwardLightmapBinding* lightmap,
                                render::MaterialColorCommands* color,
                                rhi::BindGroupHandle indexedMaterials, ColorBindings* cache)
    -> Result<void> {
    return std::visit(
        [&](const auto& mode) -> Result<void> {
            using Shading = std::decay_t<decltype(mode)>;
            ColorBindings local;
            auto& bound = cache ? *cache : local;
            for (const auto& draw : draws) {
                if constexpr (std::is_same_v<Shading, ViewLitShading>) {
                    if (bound.pipeline != draw.pipeline) {
                        DUCT_TRY(commandList.SetPipeline(draw.pipeline));
                        DUCT_TRY(commandList.SetBindGroup(0, pipelineLayout, frameBindGroup));
                        bound.environment.Reset();
                        if (shadowBindGroup.IsValid()) {
                            DUCT_TRY(commandList.SetBindGroup(3, pipelineLayout, shadowBindGroup));
                        }
                        bound.pipeline = draw.pipeline;
                    }
                }
                if constexpr (std::is_same_v<Shading, ViewLitShading>) {
                    const auto binding = draw.environmentBindGroup.IsValid()
                                             ? draw.environmentBindGroup
                                             : environmentBindGroup;
                    if (bound.environment != binding) {
                        DUCT_TRY(commandList.SetBindGroup(2, pipelineLayout, binding));
                        bound.environment = binding;
                    }
                }
                DUCT_TRY(commandList.SetVertexBuffer(draw.vertexBuffer));
                DUCT_TRY(commandList.SetIndexBuffer(draw.indexBuffer));
                if constexpr (std::is_same_v<Shading, ViewLitShading>) {
                    if (!bound.materials) {
                        if (!indexedMaterials.IsValid())
                            return Result<void>::Err(
                                ErrorCode::InvalidState,
                                "Forward color requires an indexed material version",
                                ErrorSubsystem::Rendering);
                        DUCT_TRY(commandList.SetBindGroup(1, pipelineLayout, indexedMaterials));
                        bound.materials = true;
                        ++color->materialGroupBinds;
                    }
                    DUCT_TRY(BindMaterialSelector(commandList, materialSelector_, draw));
                    ++color->selectorVbBinds;
                    DUCT_TRY(PushModel(commandList, pipelineLayout, draw, lightmap));
                } else {
                    const WireframePushConstants push{draw.model, mode.color};
                    DUCT_TRY(commandList.PushConstants(pipelineLayout,
                                                       rhi::ShaderStageMask::Vertex |
                                                           rhi::ShaderStageMask::Fragment,
                                                       0, std::as_bytes(std::span{&push, 1})));
                }
                DUCT_TRY(commandList.DrawIndexed(draw.indexCount, 1, draw.firstIndex,
                                                 draw.vertexOffset));
                if (color)
                    ++color->colorDraws;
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
                          rhi::BindGroupLayoutHandle wireframeFrameLayout,
                          rhi::BindGroupLayoutHandle environmentLayout, rhi::Format colorFormat,
                          rhi::Format depthFormat,
                          std::span<const shader::PushConstantRange> pushConstants,
                          const shader::Library& shaderLibrary,
                          rhi::BindGroupLayoutHandle indexedLayout,
                          rhi::BufferHandle materialSelector, bool localReflections, bool clustered,
                          bool lightmapped) -> Result<std::unique_ptr<GeometryPass>> {
    // Keep the creation-time lookup results; diagnostics are required only when selected.
    const auto find = [&](const char* id, const char* variant,
                          shader::Stage stage) -> Result<shader::Package> {
        const shader::VariantKey key{.shader = {id}, .variant = variant, .entryPoint = {"main"}};
        return shaderLibrary.FindVariantStage(key, stage, device.GetBackend());
    };
    auto pass = std::unique_ptr<GeometryPass>(new GeometryPass());
    pass->device_ = &device;
    pass->shaderLibrary_ = &shaderLibrary;
    pass->geometryFrameLayout_ = wireframeFrameLayout;
    pass->indexedLayout_ = indexedLayout;
    pass->materialSelector_ = materialSelector;
    pass->clustered_ = clustered || lightmapped;
    pass->lightmapped_ = lightmapped;
    pass->baseLayouts_ = {frameLayout, indexedLayout, environmentLayout};
    if (!pass->clustered_) {
        pass->indirectFragmentPackages_.emplace(std::array{
            find("scene_renderer.forward",
                 localReflections ? "local_reflections_indirect_debug" : "indirect_debug",
                 shader::Stage::Fragment),
            find("scene_renderer.forward",
                 localReflections ? "shadowed_local_reflections_indirect_debug"
                                  : "shadowed_indirect_debug",
                 shader::Stage::Fragment),
        });
    }
    const auto shadowVariants =
        SelectForwardShaderVariants(localReflections, clustered, lightmapped, true);
    pass->mediumBaseVariants_ = {
        SelectForwardShaderVariants(localReflections, clustered, lightmapped, false).fragment,
        shadowVariants.fragment};
    DUCT_TRY_ASSIGN(pass->shadowedVertexPackage_,
                    find("scene_renderer.forward", shadowVariants.vertex, shader::Stage::Vertex));
    DUCT_TRY_ASSIGN(
        pass->shadowedFragmentPackage_,
        find("scene_renderer.forward", shadowVariants.fragment, shader::Stage::Fragment));
    DUCT_TRY_ASSIGN(pass->shadowDepthVertexPackage_,
                    find("scene_renderer.shadow_depth", "default", shader::Stage::Vertex));

    auto failError = [&device, &pass,
                      clustered](Error error) -> Result<std::unique_ptr<GeometryPass>> {
        if (!clustered)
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

    std::array<rhi::BindGroupLayoutHandle, 3> bindGroupLayouts{frameLayout, indexedLayout,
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

    rhi::VertexBufferLayoutDesc vbLayout{
        .binding = 0,
        .stride = static_cast<std::uint32_t>(sizeof(resource::StaticMeshVertex)),
        .attributes = std::span<const rhi::VertexAttributeDesc>(kStaticVertexAttributes),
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
        auto wireframe = pass->CreateWireframe(shaderLibrary, wireframeFrameLayout, pipelineDesc);
        if (wireframe.IsErr()) {
            return failError(std::move(wireframe).TakeError());
        }
    }
    return Result<std::unique_ptr<GeometryPass>>::Ok(std::move(pass));
}

auto GeometryPass::PrewarmKnownPipelines() -> Result<void> {
    constexpr auto mode = rhi::detail::PipelineCreationMode::PrewarmIfSeen;
    constexpr auto identity = math::float4x4::Identity();
    constexpr auto opaque = scene_renderer::RenderQueue::Opaque;
    for (const bool prepass : {false, true}) {
        DUCT_TRY(GetOrCreatePipeline(opaque, false, identity, false, false, prepass, false, mode)
                     .Map([](auto) {}));
    }
    return GetOrCreateDepthNormalPipeline(false, false, identity, false, mode).Map([](auto) {});
}

auto GeometryPass::GetOrCreatePipeline(scene_renderer::RenderQueue queue, bool doubleSided,
                                       const math::float4x4& model, bool shadowed,
                                       bool indirectDebug, bool depthPrepassed, bool volumetric,
                                       rhi::detail::PipelineCreationMode mode, bool water)
    -> Result<rhi::PipelineHandle> {
    const bool reflected = IsReflectedTransform(model);
    const bool transparent = queue == scene_renderer::RenderQueue::Transparent;
    const bool useIndirectDebugShader = indirectDebug && !clustered_;
    const bool usePrepassDepth = depthPrepassed && !transparent;
    const std::size_t index = (usePrepassDepth ? 16U : 0U) | (useIndirectDebugShader ? 8U : 0U) |
                              (transparent ? 4U : 0U) | (doubleSided ? 2U : 0U) |
                              (reflected ? 1U : 0U);
    const bool froxel = volumetric && transparent && !indirectDebug;
    auto& pipeline = water    ? waterShaders_[shadowed][froxel].pipelines[index & 3]
                     : froxel ? froxelPipelines_[shadowed][index & 3U]
                              : (shadowed ? shadowedPipelines_ : pipelines_)[index];
    if (pipeline.IsValid())
        return Result<rhi::PipelineHandle>::Ok(pipeline);
    const rhi::VertexBufferLayoutDesc vertices{.binding = 0,
                                               .stride = sizeof(resource::StaticMeshVertex),
                                               .attributes = kStaticVertexAttributes};
    DUCT_TRY_ASSIGN(auto state, MakeDrawQueuePipelineState(queue, depthFormat_));
    rhi::GraphicsPipelineDesc desc;
    if (usePrepassDepth) {
        state.depthStencil.depthCompareOp = rhi::CompareOp::Equal;
        state.depthStencil.depthWriteEnable = false;
    }
    desc.vertexShader = shadowed ? shadowedVertexShader_ : vertexShader_;
    desc.fragmentShader = shadowed ? shadowedFragmentShader_ : fragmentShader_;
    if (water || froxel) {
        auto& shader = water ? waterShaders_[shadowed][froxel].shader : froxelShaders_[shadowed];
        if (!shader.IsValid()) {
            const auto variant = std::string(mediumBaseVariants_[shadowed]) +
                                 (froxel ? "_froxel" : "") + (water ? "_water" : "");
            DUCT_TRY_ASSIGN(auto package, shaderLibrary_->FindVariantStage(
                                              {.shader = {"scene_renderer.forward"},
                                               .variant = variant,
                                               .entryPoint = {"main"}},
                                              shader::Stage::Fragment, device_->GetBackend()));
            DUCT_TRY_ASSIGN(shader, LoadShaderModule(*device_, package, "scene_froxel_frag"));
        }
        desc.fragmentShader = shader;
    } else if (useIndirectDebugShader) {
        const std::size_t shaderIndex = shadowed ? 1U : 0U;
        auto& shader = indirectFragmentShaders_[shaderIndex];
        if (!shader.IsValid()) {
            const auto& package = (*indirectFragmentPackages_)[shaderIndex];
            if (package.IsErr()) {
                Error error = package.GetError();
                return duct::PropagateError(std::move(error),
                                            "Forward indirect lighting view shader unavailable");
            }
            DUCT_TRY_ASSIGN(
                shader, LoadShaderModule(*device_, package.Unwrap(), "scene_indirect_debug_frag"));
        }
        desc.fragmentShader = shader;
    }
    desc.pipelineLayout = water      ? waterLayouts_[shadowed]
                          : shadowed ? shadowedLayout_
                                     : pipelineLayout_;
    std::array layouts{vertices, LightmapRectLayout(), MaterialSelectorInput(7)};
    if (!lightmapped_)
        layouts[1] = layouts[2];
    desc.vertexBuffers = std::span{layouts}.first(lightmapped_ ? 3 : 2);
    desc.colorAttachmentFormat = colorFormat_;
    desc.depthStencil = state.depthStencil;
    desc.colorBlend = state.colorBlend;
    desc.cullMode = doubleSided ? rhi::CullMode::None : rhi::CullMode::Back;
    desc.frontFace = reflected ? rhi::FrontFace::Clockwise : rhi::FrontFace::CounterClockwise;
    desc.debugName = "forward_material_pipeline";
    desc.creationMode = mode;
    DUCT_TRY_ASSIGN(pipeline, device_->CreateGraphicsPipeline(desc));
    return Result<rhi::PipelineHandle>::Ok(pipeline);
}

auto GeometryPass::GetOrCreateDepthNormalPipeline(bool masked, bool doubleSided,
                                                  const math::float4x4& model, bool shadowed,
                                                  rhi::detail::PipelineCreationMode mode)
    -> Result<rhi::PipelineHandle> {
    auto& programs = depthNormalPrograms_[shadowed];
    const bool reflected = IsReflectedTransform(model);
    auto& pipeline =
        programs.pipelines[(masked ? 4U : 0U) | (doubleSided ? 2U : 0U) | (reflected ? 1U : 0U)];
    if (pipeline.IsValid())
        return Result<rhi::PipelineHandle>::Ok(pipeline);
    if (!programs.layout.IsValid()) {
        // Retain the main VS register space; only Frame b0 and (for Mask) Material are bound.
        const std::array layouts{geometryFrameLayout_, indexedLayout_, baseLayouts_[2],
                                 shadowBindGroupLayout_};
        constexpr std::array ranges{
            rhi::PushConstantRange{.stages = rhi::ShaderStageMask::Vertex, .offset = 0, .size = 64},
            rhi::PushConstantRange{
                .stages = rhi::ShaderStageMask::Fragment, .offset = 64, .size = 48}};
        DUCT_TRY_ASSIGN(programs.layout,
                        device_->CreatePipelineLayout(
                            {.bindGroupLayouts = std::span{layouts}.first(shadowed ? 4 : 3),
                             .pushConstantRanges = ranges,
                             .debugName = "scene_depth_normal_layout"}));
    }
    auto& fragment = programs.fragments[masked];
    const char* variant = masked && lightmapped_
                              ? (shadowed ? "shadowed_lightmapped_masked" : "lightmapped_masked")
                              : (shadowed ? (masked ? "shadowed_masked" : "shadowed_opaque")
                                          : (masked ? "masked" : "opaque"));
    if (!fragment.IsValid()) {
        DUCT_TRY_ASSIGN(auto package, shaderLibrary_->FindVariantStage(
                                          {.shader = {"scene_renderer.depth_normal"},
                                           .variant = variant,
                                           .entryPoint = {"main"}},
                                          shader::Stage::Fragment, device_->GetBackend()));
        DUCT_TRY_ASSIGN(fragment, LoadShaderModule(*device_, package, "scene_depth_normal_frag"));
    }
    auto& vertex = programs.vertices[masked];
    const char* vertexVariant =
        lightmapped_ && !masked ? (shadowed ? "shadowed_lightmapped_opaque" : "lightmapped_opaque")
                                : variant;
    if (!vertex.IsValid()) {
        DUCT_TRY_ASSIGN(auto vertexPackage, shaderLibrary_->FindVariantStage(
                                                {.shader = {"scene_renderer.depth_normal"},
                                                 .variant = vertexVariant,
                                                 .entryPoint = {"main"}},
                                                shader::Stage::Vertex, device_->GetBackend()));
        DUCT_TRY_ASSIGN(vertex,
                        LoadShaderModule(*device_, vertexPackage, "scene_depth_normal_vert"));
    }
    const rhi::VertexBufferLayoutDesc vertices{.binding = 0,
                                               .stride = sizeof(resource::StaticMeshVertex),
                                               .attributes = kStaticVertexAttributes};
    rhi::GraphicsPipelineDesc desc;
    desc.vertexShader = vertex;
    desc.fragmentShader = fragment;
    desc.pipelineLayout = programs.layout;
    std::array layouts{vertices, LightmapRectLayout(), MaterialSelectorInput(7)};
    if (masked && !lightmapped_)
        layouts[1] = layouts[2];
    desc.vertexBuffers = std::span{layouts}.first(1U + lightmapped_ + masked);
    desc.colorAttachmentFormat = kSceneViewNormalFormat;
    desc.depthStencil.depthTestEnable = desc.depthStencil.depthWriteEnable = true;
    desc.depthStencil.depthCompareOp = rhi::CompareOp::Less;
    desc.depthStencil.depthAttachmentFormat = depthFormat_;
    desc.cullMode = doubleSided ? rhi::CullMode::None : rhi::CullMode::Back;
    desc.frontFace = reflected ? rhi::FrontFace::Clockwise : rhi::FrontFace::CounterClockwise;
    desc.debugName = "forward_depth_normal_pipeline";
    desc.creationMode = mode;
    DUCT_TRY_ASSIGN(pipeline, device_->CreateGraphicsPipeline(desc));
    return Result<rhi::PipelineHandle>::Ok(pipeline);
}

auto GeometryPass::EnsureShadows(rhi::BindGroupLayoutHandle shadowLayout) -> Result<void> {
    if (shadowedLayout_.IsValid())
        return Result<void>::Ok();
    DUCT_TRY(EnsureShadowDepth());
    shadowBindGroupLayout_ = shadowLayout;
    DUCT_TRY_ASSIGN(shadowedVertexShader_,
                    LoadShaderModule(*device_, shadowedVertexPackage_, "scene_shadowed_vert"));
    DUCT_TRY_ASSIGN(shadowedFragmentShader_,
                    LoadShaderModule(*device_, shadowedFragmentPackage_, "scene_shadowed_frag"));
    const std::array layouts{baseLayouts_[0], baseLayouts_[1], baseLayouts_[2], shadowLayout};
    const rhi::PushConstantRange model{
        .stages = rhi::ShaderStageMask::Vertex, .offset = 0, .size = 64};
    DUCT_TRY_ASSIGN(shadowedLayout_,
                    device_->CreatePipelineLayout(
                        {.bindGroupLayouts = layouts,
                         .pushConstantRanges = std::span{&model, 1},
                         .debugName = lightmapped_ ? "lightmapped_scene_shadowed_layout"
                                                   : "scene_shadowed_layout"}));
    return Result<void>::Ok();
}

auto GeometryPass::EnsureShadowDepth() -> Result<void> {
    if (shadowDepthLayout_.IsValid())
        return Result<void>::Ok();
    if (!shadowDepthVertexShader_.IsValid()) {
        DUCT_TRY_ASSIGN(shadowDepthVertexShader_,
                        LoadShaderModule(*device_, shadowDepthVertexPackage_, "shadow_depth_vert"));
    }
    const auto loadMask = [&](shader::Stage stage) -> Result<rhi::ShaderHandle> {
        DUCT_TRY_ASSIGN(const auto package,
                        shaderLibrary_->FindVariantStage({.shader = {"scene_renderer.shadow_depth"},
                                                          .variant = "masked",
                                                          .entryPoint = {"main"}},
                                                         stage, device_->GetBackend()));
        return LoadShaderModule(*device_, package, "shadow_depth_mask");
    };
    if (!shadowDepthMaskedVertexShader_.IsValid()) {
        DUCT_TRY_ASSIGN(shadowDepthMaskedVertexShader_, loadMask(shader::Stage::Vertex));
    }
    if (!shadowDepthMaskShader_.IsValid()) {
        DUCT_TRY_ASSIGN(shadowDepthMaskShader_, loadMask(shader::Stage::Fragment));
    }
    const rhi::PushConstantRange depth{
        .stages = rhi::ShaderStageMask::Vertex, .offset = 0, .size = 128};
    const std::array layouts{baseLayouts_[0], indexedLayout_};
    DUCT_TRY_ASSIGN(shadowDepthLayout_,
                    device_->CreatePipelineLayout({.bindGroupLayouts = layouts,
                                                   .pushConstantRanges = std::span{&depth, 1},
                                                   .debugName = "shadow_depth_layout"}));
    return Result<void>::Ok();
}

auto GeometryPass::EnsureClippedShadowDepth(rhi::BindGroupLayoutHandle clipPlaneLayout)
    -> Result<void> {
    if (clippedShadowLayout_.IsValid())
        return Result<void>::Ok();
    const auto load = [&](const char* variant, shader::Stage stage) -> Result<rhi::ShaderHandle> {
        DUCT_TRY_ASSIGN(auto package, shaderLibrary_->FindVariantStage(
                                          {.shader = {"scene_renderer.shadow_depth_clipped"},
                                           .variant = variant,
                                           .entryPoint = {"main"}},
                                          stage, device_->GetBackend()));
        return LoadShaderModule(*device_, package, variant);
    };
    constexpr std::array variants{"opaque", "masked"};
    for (std::size_t i = 0; i < variants.size(); ++i) {
        if (!clippedShadowVertices_[i].IsValid()) {
            DUCT_TRY_ASSIGN(clippedShadowVertices_[i], load(variants[i], shader::Stage::Vertex));
        }
        if (!clippedShadowFragments_[i].IsValid()) {
            DUCT_TRY_ASSIGN(clippedShadowFragments_[i], load(variants[i], shader::Stage::Fragment));
        }
    }
    const std::array layouts{clipPlaneLayout, indexedLayout_};
    const rhi::PushConstantRange push{
        .stages = rhi::ShaderStageMask::Vertex, .offset = 0, .size = 128};
    DUCT_TRY_ASSIGN(clippedShadowLayout_,
                    device_->CreatePipelineLayout({.bindGroupLayouts = layouts,
                                                   .pushConstantRanges = std::span{&push, 1},
                                                   .debugName = "shadow_depth_clipped_layout"}));
    return Result<void>::Ok();
}

auto GeometryPass::GetOrCreateShadowPipeline(bool masked, bool doubleSided,
                                             const math::float4x4& model, bool clipped)
    -> Result<rhi::PipelineHandle> {
    const bool reflected = IsReflectedTransform(model);
    const std::size_t index = (masked ? 4U : 0U) | (doubleSided ? 2U : 0U) | (reflected ? 1U : 0U);
    auto& pipelines = clipped ? clippedShadowPipelines_ : shadowDepthPipelines_;
    if (pipelines[index].IsValid())
        return Result<rhi::PipelineHandle>::Ok(pipelines[index]);
    std::array attributes{kStaticVertexAttributes[0], kStaticVertexAttributes[2],
                          kStaticVertexAttributes[4], kStaticVertexAttributes[5]};
    for (std::uint32_t i = 0; i < attributes.size(); ++i)
        attributes[i].location = i;
    const rhi::VertexBufferLayoutDesc vertices{
        .binding = 0,
        .stride = sizeof(resource::StaticMeshVertex),
        .attributes = std::span{attributes}.first(clipped && !masked ? 1 : attributes.size())};
    rhi::GraphicsPipelineDesc desc;
    const std::size_t variant = masked ? 1 : 0;
    desc.vertexShader = clipped
                            ? clippedShadowVertices_[variant]
                            : (masked ? shadowDepthMaskedVertexShader_ : shadowDepthVertexShader_);
    if (clipped)
        desc.fragmentShader = clippedShadowFragments_[variant];
    else if (masked)
        desc.fragmentShader = shadowDepthMaskShader_;
    desc.pipelineLayout = clipped ? clippedShadowLayout_ : shadowDepthLayout_;
    const std::array layouts{vertices, MaterialSelectorInput(4)};
    desc.vertexBuffers = std::span{layouts}.first(masked ? 2 : 1);
    desc.depthStencil.depthAttachmentFormat = rhi::Format::D32_SFloat;
    desc.depthStencil.depthTestEnable = true;
    desc.depthStencil.depthWriteEnable = true;
    desc.depthStencil.depthCompareOp = rhi::CompareOp::Less;
    desc.cullMode = doubleSided ? rhi::CullMode::None : rhi::CullMode::Back;
    desc.frontFace = reflected ? rhi::FrontFace::Clockwise : rhi::FrontFace::CounterClockwise;
    desc.debugName =
        clipped ? "shadow_depth_clipped" : (masked ? "shadow_depth_mask" : "shadow_depth_opaque");
    DUCT_TRY_ASSIGN(pipelines[index], device_->CreateGraphicsPipeline(desc));
    return Result<rhi::PipelineHandle>::Ok(pipelines[index]);
}

void CullShadowCasters(GeometryDraws& draws, std::span<const math::AABB> worldBounds,
                       std::span<const CascadeData> cascades, const LocalShadowPlan* local,
                       std::span<const math::float4x4> refracted) {
    draws.visibleShadowCasterIndices.clear();
    for (auto& visible : draws.cascadeCasters) {
        visible.clear();
    }
    draws.refractedShadowCasters.resize(refracted.size());
    for (auto& visible : draws.refractedShadowCasters) {
        visible.clear();
    }
    draws.localShadowFaceCasters.clear();
    draws.clippedShadowCasters.clear();
    std::array<math::Frustum, kMaxLocalShadowFaces> localFrustums;
    if (local) {
        draws.localShadowFaceCasters.resize(local->faces.size());
        for (std::size_t i = 0; i < local->faces.size(); ++i)
            localFrustums[i] =
                math::BuildFrustumFromViewProjection(local->faces[i].logicalWorldToClip);
    }
    const auto inside = [](const math::float4x4& shadowMatrix, const math::AABB& world) {
        const auto bounds = math::TransformAABB(shadowMatrix, world);
        return !(bounds.max.x < -1 || bounds.min.x > 1 || bounds.max.y < -1 || bounds.min.y > 1 ||
                 bounds.max.z < 0 || bounds.min.z > 1);
    };
    for (std::size_t caster = 0; caster < worldBounds.size(); ++caster) {
        const auto preparedIndex = draws.visibleShadowCasterIndices.size();
        bool visible = false;
        for (std::size_t cascade = 0; cascade < cascades.size(); ++cascade) {
            if (!inside(cascades[cascade].shadowMatrix, worldBounds[caster]))
                continue;
            draws.cascadeCasters[cascade].push_back(preparedIndex);
            visible = true;
        }
        for (std::size_t level = 0; level < refracted.size(); ++level) {
            if (!inside(refracted[level], worldBounds[caster]))
                continue;
            draws.refractedShadowCasters[level].push_back(preparedIndex);
            visible = true;
        }
        bool clipped = false;
        if (local) {
            for (const auto& grant : local->grants) {
                if (!LocalShadowLightIntersects(grant, worldBounds[caster]))
                    continue;
                for (auto face = grant.firstFace; face < grant.firstFace + grant.faceCount;
                     ++face) {
                    if (!LocalShadowCasterIntersects(localFrustums[face], worldBounds[caster]))
                        continue;
                    draws.localShadowFaceCasters[face].push_back(preparedIndex);
                    clipped |= grant.key.kind == scene_renderer::LocalLightKind::Rectangle;
                    visible = true;
                }
            }
        }
        if (visible) {
            draws.visibleShadowCasterIndices.push_back(caster);
            draws.clippedShadowCasters.push_back(clipped);
        }
    }
}

auto GeometryPass::RecordShadow(rhi::CommandList& commandList, const GeometryDraws& draws,
                                const math::float4x4& shadowMatrix, std::size_t cascade)
    -> Result<void> {
    return RecordShadowFace(commandList, draws, shadowMatrix, draws.cascadeCasters[cascade]);
}

auto GeometryPass::RecordShadowFace(rhi::CommandList& commandList, const GeometryDraws& draws,
                                    const math::float4x4& shadowMatrix,
                                    std::span<const std::size_t> casters,
                                    rhi::BindGroupHandle clipPlane) -> Result<void> {
    if (casters.empty())
        return Result<void>::Ok();
    std::array<math::float4x4, 2> constants{math::float4x4::Identity(), shadowMatrix};
    const bool clipped = clipPlane.IsValid();
    const auto layout = clipped ? clippedShadowLayout_ : shadowDepthLayout_;
    const auto pipelineFor = [clipped](const DrawCommand& draw) {
        return clipped ? draw.clippedShadowPipeline : draw.pipeline;
    };
    // Every PSO in this face shares one layout. D3D12 still invalidates IA bindings on a PSO
    // change.
    const bool resetsInputAssembly = device_->GetBackend() == rhi::Backend::D3D12;
    auto lastPipeline = pipelineFor(draws.shadowCasters[casters.front()]);
    DUCT_TRY(commandList.SetPipeline(lastPipeline));
    if (clipped)
        DUCT_TRY(commandList.SetBindGroup(0, layout, clipPlane));

    bool indexedBound = false;
    rhi::BufferHandle lastVertexBuffer, lastIndexBuffer;
    for (const auto index : casters) {
        const auto& draw = draws.shadowCasters[index];
        if (const auto pipeline = pipelineFor(draw); pipeline != lastPipeline) {
            DUCT_TRY(commandList.SetPipeline(pipeline));
            lastPipeline = pipeline;
            indexedBound = false;
            if (resetsInputAssembly) {
                lastVertexBuffer.Reset();
                lastIndexBuffer.Reset();
            }
        }
        if (draw.alphaMasked) {
            if (!indexedBound) {
                DUCT_TRY(commandList.SetBindGroup(1, layout, draws.indexedMaterials));
                indexedBound = true;
            }
            DUCT_TRY(BindMaterialSelector(commandList, materialSelector_, draw));
        }
        constants[0] = draw.model;
        DUCT_TRY(commandList.PushConstants(layout, rhi::ShaderStageMask::Vertex, 0,
                                           std::as_bytes(std::span{constants})));
        if (draw.vertexBuffer != lastVertexBuffer) {
            DUCT_TRY(commandList.SetVertexBuffer(draw.vertexBuffer));
            lastVertexBuffer = draw.vertexBuffer;
        }
        if (draw.indexBuffer != lastIndexBuffer) {
            DUCT_TRY(commandList.SetIndexBuffer(draw.indexBuffer));
            lastIndexBuffer = draw.indexBuffer;
        }
        DUCT_TRY(commandList.DrawIndexed(draw.indexCount, 1, draw.firstIndex, draw.vertexOffset));
    }
    return Result<void>::Ok();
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
    for (auto& programs : depthNormalPrograms_) {
        for (auto pipeline : programs.pipelines)
            device_->DestroyGraphicsPipeline(pipeline);
        device_->DestroyPipelineLayout(programs.layout);
        for (auto fragment : programs.fragments)
            device_->DestroyShaderModule(fragment);
        for (const auto vertex : programs.vertices)
            if (vertex.IsValid())
                device_->DestroyShaderModule(vertex);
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
    for (const auto& variants : froxelPipelines_)
        for (auto pipeline : variants)
            device_->DestroyGraphicsPipeline(pipeline);
    for (auto& flags : waterShaders_)
        for (auto& v : flags) {
            for (auto h : v.pipelines)
                if (h.IsValid())
                    device_->DestroyGraphicsPipeline(h);
            if (v.shader.IsValid())
                device_->DestroyShaderModule(v.shader);
        }
    for (auto h : waterLayouts_)
        if (h.IsValid())
            device_->DestroyPipelineLayout(h);
    for (auto shader : froxelShaders_)
        device_->DestroyShaderModule(shader);
    for (auto& pipeline : shadowedPipelines_)
        device_->DestroyGraphicsPipeline(pipeline);
    for (auto& pipeline : shadowDepthPipelines_)
        device_->DestroyGraphicsPipeline(pipeline);
    for (auto pipeline : clippedShadowPipelines_)
        device_->DestroyGraphicsPipeline(pipeline);
    device_->DestroyPipelineLayout(clippedShadowLayout_);
    for (auto fragment : clippedShadowFragments_)
        device_->DestroyShaderModule(fragment);
    for (auto vertex : clippedShadowVertices_)
        device_->DestroyShaderModule(vertex);
    device_->DestroyPipelineLayout(shadowedLayout_);
    device_->DestroyPipelineLayout(shadowDepthLayout_);
    device_->DestroyShaderModule(shadowedVertexShader_);
    device_->DestroyShaderModule(shadowedFragmentShader_);
    device_->DestroyShaderModule(shadowDepthVertexShader_);
    device_->DestroyShaderModule(shadowDepthMaskedVertexShader_);
    device_->DestroyShaderModule(shadowDepthMaskShader_);
    device_->DestroyPipelineLayout(pipelineLayout_);
    pipelineLayout_.Reset();
    device_->DestroyShaderModule(fragmentShader_);
    fragmentShader_.Reset();
    for (auto& shader : indirectFragmentShaders_) {
        device_->DestroyShaderModule(shader);
        shader.Reset();
    }
    device_->DestroyShaderModule(vertexShader_);
    vertexShader_.Reset();
    device_ = nullptr;
}

auto GeometryPass::Prepare(GeometryDraws& draws, std::span<const scene_renderer::RenderItem> items,
                           const math::float4x4& viewMatrix, resource::AssetRegistry& assets,
                           resource::Registry& resources, render_residency::Manager& residency,
                           PipelineFrameDiagnostics& diagnostics,
                           render_residency::UploadTransaction* upload,
                           std::span<const scene_renderer::RenderItem> shadowCasters, bool shadowed,
                           render::IndirectLightingView indirectView,
                           const scene_renderer::ViewReflectionProbes* reflectionProbes,
                           bool depthPrepassed, bool useMipBias, bool volumetric, bool lit,
                           const render_residency::MaterialTextureView* materialView,
                           bool deferSurfacePipelines,
                           std::span<const scene_renderer::RenderItem> contactItems)
    -> Result<void> {
    draws.opaqueColor = {};
    draws.transparentColor = {};
    draws.pendingUploads = false;
    draws.opaque.clear();
    draws.alphaTest.clear();
    draws.transparent.clear();
    draws.geometry.clear();
    draws.shadowCasters.clear();
    draws.oceanContact.clear();
    if (items.empty() && draws.visibleShadowCasterIndices.empty() && contactItems.empty()) {
        return Result<void>::Ok();
    }

    std::optional<MaterialTextureFallbacks> fallbacks;
    resource::MaterialTextureLookup textureLookup(resources, assets);
    using MaterialHandle = resource::Handle<resource::MaterialResource>;
    std::unordered_map<MaterialHandle, PreparedItemMaterial, MaterialHandle::Hash> materialBindings;
    const auto role = materialView ? materialView->priority : render::MaterialTextureViewRole::None;
    const bool frozen = role == render::MaterialTextureViewRole::FrozenCapture;

    draws.opaque.reserve(items.size());
    draws.alphaTest.reserve(items.size());
    draws.transparent.reserve(items.size());
    draws.geometry.reserve(items.size());
    std::vector<scene_renderer::RenderItem> transparentItems;
    transparentItems.reserve(items.size());

    auto appendItem = [&](const scene_renderer::RenderItem& item,
                          std::vector<DrawCommand>& outCommands, bool clipped = false,
                          bool positionOnly = false) -> Result<void> {
        if (item.kind != scene_renderer::RenderItemKind::StaticMesh) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Forward geometry pass only supports static mesh RenderItems",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (item.visibility != scene_renderer::VisibilityClassification::Visible &&
            !(item.queue == scene_renderer::RenderQueue::ShadowCaster &&
              item.visibility == scene_renderer::VisibilityClassification::Culled)) {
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
        auto meshGpuResult =
            upload != nullptr
                ? residency.PrepareFrameMesh(item.meshAssetId, item.resolvedMesh, mesh, *upload)
                : residency.GetOrUploadMesh(item.resolvedMesh, mesh).Map([](const auto& record) {
                      return &record.get();
                  });
        if (meshGpuResult.IsErr()) {
            return duct::PropagateError(std::move(meshGpuResult).TakeError(),
                                        "Forward mesh GPU upload failed for RenderItem");
        }
        const auto* meshRecord = meshGpuResult.Unwrap();
        if (!meshRecord) {
            draws.pendingUploads = true;
            return Result<void>::Ok();
        }
        const auto& meshGpu = *meshRecord;
        const auto replacedMesh = meshGpu.resourceHandle != item.resolvedMesh;
        if (replacedMesh && item.submeshIndex >= meshGpu.subMeshes.size())
            return Result<void>::Ok();
        const auto firstIndex =
            replacedMesh ? meshGpu.subMeshes[item.submeshIndex].indexOffset : item.firstIndex;
        const auto indexCount =
            replacedMesh ? meshGpu.subMeshes[item.submeshIndex].indexCount : item.indexCount;

        if (positionOnly) {
            outCommands.push_back(
                DrawCommand{.vertexBuffer = meshGpu.vertexBuffer,
                            .indexBuffer = meshGpu.indexBuffer,
                            .firstIndex = firstIndex,
                            .indexCount = indexCount,
                            .model = item.worldFromLocal,
                            .reflected = IsReflectedTransform(item.worldFromLocal)});
            return Result<void>::Ok();
        }
        const bool caster = item.queue == scene_renderer::RenderQueue::ShadowCaster;
        DUCT_TRY_ASSIGN(const auto asset, resources.Get(item.resolvedMaterial));
        const auto& material = asset.get();
        const bool alphaMasked = material.GetAlphaMode() == resource::MaterialAlphaMode::Mask;
        gpu_runtime::MaterialRowHandle row;
        std::array<rhi::TextureHandle, 5> materialImages{};
        if ((lit && !caster) || (caster && alphaMasked)) {
            if (!fallbacks) {
                DUCT_TRY_ASSIGN(auto resolved,
                                CreateStandardPBRFallbackTextures(residency, upload));
                fallbacks = std::move(resolved);
            }
            PreparedItemMaterial prepared;
            const auto cached = materialBindings.find(item.resolvedMaterial);
            const auto* binding = &prepared;
            if (cached != materialBindings.end()) {
                binding = &cached->second;
                diagnostics.fallbackTextureUseCount += binding->fallbackCount;
            } else {
                bool reusable = true;
                DUCT_TRY_ASSIGN(prepared,
                                PrepareItemMaterial(assets, resources, textureLookup, residency,
                                                    diagnostics, item, material, *fallbacks, upload,
                                                    frozen, reusable));
                if (reusable && prepared.resident)
                    materialBindings.emplace(item.resolvedMaterial, prepared);
            }
            if (!binding->resident) {
                draws.pendingUploads = true;
                return Result<void>::Ok();
            }
            if (!caster && role != render::MaterialTextureViewRole::None && !frozen &&
                binding->hasStreamable)
                OfferItemMaterialMips(*binding, item, material, mesh, *materialView, residency);
            row = binding->resident->indexedRow;
            materialImages = binding->resident->indexedImages;
        }

        rhi::PipelineHandle pipeline;
        if (caster) {
            DUCT_TRY_ASSIGN(pipeline,
                            GetOrCreateShadowPipeline(alphaMasked, material.IsDoubleSided(),
                                                      item.worldFromLocal));
        }
        rhi::PipelineHandle clippedShadowPipeline;
        if (clipped) {
            DUCT_TRY_ASSIGN(clippedShadowPipeline,
                            GetOrCreateShadowPipeline(alphaMasked, material.IsDoubleSided(),
                                                      item.worldFromLocal, true));
        }
        outCommands.push_back(DrawCommand{
            .vertexBuffer = meshGpu.vertexBuffer,
            .indexBuffer = meshGpu.indexBuffer,
            .firstIndex = firstIndex,
            .indexCount = indexCount,
            .vertexOffset = 0,
            .model = item.worldFromLocal,
            .lightmap = item.lightmap,
            .pipeline = pipeline,
            .clippedShadowPipeline = clippedShadowPipeline,
            .reflectionProbeMask =
                reflectionProbes && reflectionProbes->count > 0 && !caster
                    ? scene_renderer::ReflectionProbeDrawMask(
                          *reflectionProbes,
                          math::TransformAABB(
                              item.worldFromLocal,
                              replacedMesh
                                  ? meshGpu.bounds
                                  : mesh.GetAsset().submeshes[item.submeshIndex].bounds.aabb))
                    : 0,
            .entity = item.sourceRuntimeEntity,
            .doubleSided = material.IsDoubleSided(),
            .reflected = IsReflectedTransform(item.worldFromLocal),
            .indexedMaterial = row,
            .materialImages = materialImages,
            .alphaMasked = alphaMasked,
            .useMaterialBias = useMipBias && !caster,
        });
        if (caster)
            return Result<void>::Ok();
        if (lit && !deferSurfacePipelines)
            DUCT_TRY(SelectSurfacePipeline(outCommands.back(), item.queue, shadowed,
                                           indirectView != render::IndirectLightingView::Normal,
                                           depthPrepassed, volumetric));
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
            .firstIndex = firstIndex,
            .indexCount = indexCount,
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

    for (std::size_t i = 0; i < draws.visibleShadowCasterIndices.size(); ++i) {
        const auto index = draws.visibleShadowCasterIndices[i];
        DUCT_ASSERT(index < shadowCasters.size(), "Shadow visibility must match extraction");
        DUCT_TRY(
            appendItem(shadowCasters[index], draws.shadowCasters, draws.clippedShadowCasters[i]));
    }

    for (const auto& item : contactItems)
        DUCT_TRY(appendItem(item, draws.oceanContact, false, true));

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

auto GeometryPass::SelectSurfacePipeline(DrawCommand& draw, scene_renderer::RenderQueue queue,
                                         bool shadowed, bool indirectDebug, bool depthPrepassed,
                                         bool volumetric) -> Result<void> {
    const bool depthNormal = depthPrepassed && queue != scene_renderer::RenderQueue::Transparent;
    DUCT_TRY_ASSIGN(draw.pipeline,
                    GetOrCreatePipeline(queue, draw.doubleSided, draw.model, shadowed,
                                        indirectDebug, depthNormal, volumetric));
    if (depthNormal) {
        DUCT_TRY_ASSIGN(draw.depthNormalPipeline,
                        GetOrCreateDepthNormalPipeline(draw.alphaMasked, draw.doubleSided,
                                                       draw.model, shadowed));
    }
    return Result<void>::Ok();
}

auto GeometryPass::FinalizeSurfacePipelines(GeometryDraws& draws, bool shadowed,
                                            render::IndirectLightingView indirectView,
                                            bool depthPrepassed, bool volumetric) -> Result<void> {
    using enum scene_renderer::RenderQueue;
    for (auto [queue, commands] :
         {std::pair{Opaque, &draws.opaque}, std::pair{AlphaTest, &draws.alphaTest},
          std::pair{Transparent, &draws.transparent}}) {
        for (auto& draw : *commands)
            DUCT_TRY(SelectSurfacePipeline(draw, queue, shadowed,
                                           indirectView != render::IndirectLightingView::Normal,
                                           depthPrepassed, volumetric));
    }
    return Result<void>::Ok();
}

auto GeometryPass::RecordDepthNormal(rhi::CommandList& commandList, const GeometryDraws& draws,
                                     rhi::BindGroupHandle frameBindGroup,
                                     const math::float4x4& viewFromWorld, bool shadowed)
    -> Result<void> {
    const auto layout = depthNormalPrograms_[shadowed].layout;
    const auto& m = viewFromWorld.m;
    const std::array rows{math::float4{m[0][0], m[1][0], m[2][0], 0},
                          math::float4{m[0][1], m[1][1], m[2][1], 0},
                          math::float4{m[0][2], m[1][2], m[2][2], 0}};
    static_assert(sizeof(rows) == 48);
    rhi::PipelineHandle bound;
    for (const auto* queue : {&draws.opaque, &draws.alphaTest}) {
        for (const auto& draw : *queue) {
            if (bound != draw.depthNormalPipeline) {
                DUCT_TRY(commandList.SetPipeline(draw.depthNormalPipeline));
                DUCT_TRY(commandList.SetBindGroup(0, layout, frameBindGroup));
                if (draw.alphaMasked)
                    DUCT_TRY(commandList.SetBindGroup(1, layout, draws.indexedMaterials));
                DUCT_TRY(commandList.PushConstants(layout, rhi::ShaderStageMask::Fragment, 64,
                                                   std::as_bytes(std::span{rows})));
                bound = draw.depthNormalPipeline;
            }
            if (draw.alphaMasked)
                DUCT_TRY(BindMaterialSelector(commandList, materialSelector_, draw));
            DUCT_TRY(commandList.SetVertexBuffer(draw.vertexBuffer));
            DUCT_TRY(commandList.SetIndexBuffer(draw.indexBuffer));
            DUCT_TRY(
                PushModel(commandList, layout, draw, lightmapped_ ? &draws.lightmap : nullptr));
            DUCT_TRY(
                commandList.DrawIndexed(draw.indexCount, 1, draw.firstIndex, draw.vertexOffset));
        }
    }
    return Result<void>::Ok();
}

auto GeometryPass::RecordOpaqueAndAlphaTest(rhi::CommandList& commandList,
                                            const GeometryDraws& draws,
                                            rhi::BindGroupHandle frameBindGroup,
                                            rhi::BindGroupHandle environmentBindGroup,
                                            rhi::BindGroupHandle shadowBindGroup) -> Result<void> {
    ColorBindings cache;
    DUCT_TRY(DrawCommands(commandList,
                          shadowBindGroup.IsValid() ? shadowedLayout_ : pipelineLayout_,
                          draws.opaque, ViewLitShading{}, frameBindGroup, environmentBindGroup,
                          shadowBindGroup, lightmapped_ ? &draws.lightmap : nullptr,
                          &draws.opaqueColor, draws.indexedMaterials, &cache));
    return DrawCommands(commandList, shadowBindGroup.IsValid() ? shadowedLayout_ : pipelineLayout_,
                        draws.alphaTest, ViewLitShading{}, frameBindGroup, environmentBindGroup,
                        shadowBindGroup, lightmapped_ ? &draws.lightmap : nullptr,
                        &draws.opaqueColor, draws.indexedMaterials, &cache);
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

auto GeometryPass::PrepareWaterTransparent(GeometryDraws& draws, rhi::BindGroupLayoutHandle frame,
                                           bool shadowed, bool froxel) -> Result<void> {
    auto& layout = waterLayouts_[shadowed];
    if (!layout.IsValid()) {
        const std::array groups{frame, baseLayouts_[1], baseLayouts_[2], shadowBindGroupLayout_};
        const rhi::PushConstantRange model{.stages = rhi::ShaderStageMask::Vertex, .size = 64};
        DUCT_TRY_ASSIGN(layout, device_->CreatePipelineLayout(
                                    {.bindGroupLayouts = std::span{groups}.first(shadowed ? 4 : 3),
                                     .pushConstantRanges = {&model, 1},
                                     .debugName = "water_transparent_layout"}));
    }
    for (auto& draw : draws.transparent) {
        DUCT_TRY_ASSIGN(draw.pipeline,
                        GetOrCreatePipeline(scene_renderer::RenderQueue::Transparent,
                                            draw.doubleSided, draw.model, shadowed, false, false,
                                            froxel, rhi::detail::PipelineCreationMode::Demand,
                                            true));
    }
    return Result<void>::Ok();
}
auto GeometryPass::RecordTransparent(rhi::CommandList& commandList, const GeometryDraws& draws,
                                     rhi::BindGroupHandle frameBindGroup,
                                     rhi::BindGroupHandle environmentBindGroup,
                                     rhi::BindGroupHandle shadowBindGroup, bool water)
    -> Result<void> {
    return DrawCommands(commandList,
                        water                       ? waterLayouts_[shadowBindGroup.IsValid()]
                        : shadowBindGroup.IsValid() ? shadowedLayout_
                                                    : pipelineLayout_,
                        draws.transparent, ViewLitShading{}, frameBindGroup, environmentBindGroup,
                        shadowBindGroup, lightmapped_ ? &draws.lightmap : nullptr,
                        &draws.transparentColor, draws.indexedMaterials);
}

} // namespace duct::render_pipeline_forward
