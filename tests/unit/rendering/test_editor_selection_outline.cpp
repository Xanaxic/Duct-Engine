#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/overlays/editor_selection_outline.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

#include <array>
#include <limits>

namespace {

constexpr float kSelectedClassThreshold = 0.5F;
constexpr float kReferenceDepthBias = 0.0005F;

struct SelectionOutlineReferenceNeighbor {
    float selectionClass = 0.0F;
    float sceneDepth = 1.0F;
    float selectionDepth = 1.0F;
};

enum class SelectionOutlineReferenceResult : std::uint8_t {
    None,
    Visible,
    Occluded,
};

// Test-side specification fixture. This does not execute or replace the production GPU shader.
[[nodiscard]] auto EvaluateSelectionOutlineReference(
    float centerSelectionClass,
    const std::array<SelectionOutlineReferenceNeighbor, 4>& visibleRadiusNeighbors,
    const std::array<SelectionOutlineReferenceNeighbor, 4>& occludedRadiusNeighbors,
    float depthBias) noexcept -> SelectionOutlineReferenceResult {
    if (centerSelectionClass >= kSelectedClassThreshold) {
        return SelectionOutlineReferenceResult::None;
    }
    for (const auto& neighbor : visibleRadiusNeighbors) {
        if (neighbor.selectionClass >= kSelectedClassThreshold &&
            neighbor.selectionDepth <= neighbor.sceneDepth + depthBias) {
            return SelectionOutlineReferenceResult::Visible;
        }
    }
    for (const auto& neighbor : occludedRadiusNeighbors) {
        if (neighbor.selectionClass >= kSelectedClassThreshold &&
            neighbor.selectionDepth > neighbor.sceneDepth + depthBias) {
            return SelectionOutlineReferenceResult::Occluded;
        }
    }
    return SelectionOutlineReferenceResult::None;
}

[[nodiscard]] auto MakeDraw(duct::core::SceneEntityId entity,
                            duct::render::RenderOverlayMeshKind kind,
                            duct::render::RenderOverlaySurfaceCoverage coverage)
    -> duct::render::RenderOverlayMeshDraw {
    return duct::render::RenderOverlayMeshDraw{
        .sourceSceneEntity = entity,
        .kind = kind,
        .coverage = coverage,
        .vertexBuffer = duct::rhi::BufferHandle{1, 1},
        .indexBuffer = duct::rhi::BufferHandle{2, 1},
        .indexCount = 3,
    };
}

[[nodiscard]] auto PhysicalizeTransientTextures(duct::tests::rendering::MockDevice& device,
                                                const duct::frame_graph::FrameGraphBuilder& builder)
    -> duct::Result<duct::frame_graph::FrameGraphPhysicalization> {
    duct::frame_graph::FrameGraphPhysicalization physicalization;
    for (const auto& resource : builder.GetResourceDeclarations()) {
        if (resource.kind != duct::frame_graph::FrameGraphResourceKind::TransientTexture) {
            continue;
        }
        auto texture = device.CreateTexture({
            .width = resource.desc.width,
            .height = resource.desc.height,
            .depth = resource.desc.depth,
            .mipLevels = resource.desc.mipLevels,
            .arrayLayers = resource.desc.arrayLayers,
            .format = resource.desc.format,
            .dimension = resource.desc.dimension,
            .usage = resource.desc.usage,
            .samples = resource.desc.samples,
            .optimizedClearValue = resource.desc.optimizedClearValue,
            .debugName = resource.name.c_str(),
        });
        if (texture.IsErr()) {
            return duct::Result<duct::frame_graph::FrameGraphPhysicalization>::Err(
                std::move(texture).TakeError());
        }
        physicalization.textureHandles.emplace(resource.handle, texture.Unwrap());
    }
    return duct::Result<duct::frame_graph::FrameGraphPhysicalization>::Ok(
        std::move(physicalization));
}

} // namespace

TEST(EditorSelectionOutline, ReferenceRejectsSelectedCenterAndEmptyNeighborhood) {
    std::array<SelectionOutlineReferenceNeighbor, 4> emptyNeighbors{};

    EXPECT_EQ(EvaluateSelectionOutlineReference(1.0F, emptyNeighbors, emptyNeighbors,
                                                kReferenceDepthBias),
              SelectionOutlineReferenceResult::None);
    EXPECT_EQ(EvaluateSelectionOutlineReference(0.0F, emptyNeighbors, emptyNeighbors,
                                                kReferenceDepthBias),
              SelectionOutlineReferenceResult::None);
}

TEST(EditorSelectionOutline, ReferencePairsDepthPerRadiusAndPrefersVisibleEdge) {
    std::array<SelectionOutlineReferenceNeighbor, 4> visibleRadiusNeighbors{};
    std::array<SelectionOutlineReferenceNeighbor, 4> occludedRadiusNeighbors{};
    visibleRadiusNeighbors[1] = {
        .selectionClass = 1.0F,
        .sceneDepth = 0.5F,
        .selectionDepth = 0.5004F,
    };
    occludedRadiusNeighbors[2] = {
        .selectionClass = 1.0F,
        .sceneDepth = 0.5F,
        .selectionDepth = 0.6F,
    };

    EXPECT_EQ(EvaluateSelectionOutlineReference(0.0F, visibleRadiusNeighbors,
                                                occludedRadiusNeighbors, kReferenceDepthBias),
              SelectionOutlineReferenceResult::Visible);

    visibleRadiusNeighbors[1] = {};
    EXPECT_EQ(EvaluateSelectionOutlineReference(0.0F, visibleRadiusNeighbors,
                                                occludedRadiusNeighbors, kReferenceDepthBias),
              SelectionOutlineReferenceResult::Occluded);
}

TEST(EditorSelectionOutline, AdapterSelectsOnlyOpaqueStaticMeshDraws) {
    const duct::core::SceneEntityId selected{10, 20};
    const duct::core::SceneEntityId other{30, 40};
    const std::array draws{
        MakeDraw(selected, duct::render::RenderOverlayMeshKind::StaticMesh,
                 duct::render::RenderOverlaySurfaceCoverage::Opaque),
        MakeDraw(selected, duct::render::RenderOverlayMeshKind::StaticMesh,
                 duct::render::RenderOverlaySurfaceCoverage::AlphaTest),
        MakeDraw(selected, duct::render::RenderOverlayMeshKind::StaticMesh,
                 duct::render::RenderOverlaySurfaceCoverage::Transparent),
        MakeDraw(selected, duct::render::RenderOverlayMeshKind::Other,
                 duct::render::RenderOverlaySurfaceCoverage::Opaque),
        MakeDraw(other, duct::render::RenderOverlayMeshKind::StaticMesh,
                 duct::render::RenderOverlaySurfaceCoverage::Opaque),
    };
    const std::array selectedEntities{selected};

    auto selectedDraws =
        duct::render_overlays::SelectEditorSelectionOverlayDraws(draws, selectedEntities);

    ASSERT_TRUE(selectedDraws.IsOk()) << selectedDraws.GetError().Message();
    ASSERT_EQ(selectedDraws.Unwrap().size(), 1U);
    EXPECT_EQ(selectedDraws.Unwrap()[0].sourceSceneEntity, selected);
    EXPECT_EQ(selectedDraws.Unwrap()[0].coverage,
              duct::render::RenderOverlaySurfaceCoverage::Opaque);
}

TEST(EditorSelectionOutline, FrameDiagnosticsReportIneligibleSelection) {
    duct::tests::rendering::MockDevice device;
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << shaderLibrary.GetError().Message();
    auto pass = duct::render_overlays::EditorSelectionOutlinePass::Create(
        {.device = &device, .shaderLibrary = &shaderLibrary.Unwrap()});
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();

    const duct::core::SceneEntityId selected{10, 20};
    const std::array draws{
        MakeDraw(selected, duct::render::RenderOverlayMeshKind::StaticMesh,
                 duct::render::RenderOverlaySurfaceCoverage::AlphaTest),
        MakeDraw(selected, duct::render::RenderOverlayMeshKind::StaticMesh,
                 duct::render::RenderOverlaySurfaceCoverage::Transparent),
    };
    const std::array selectedEntities{selected};

    ASSERT_TRUE(pass.Unwrap()->SetFrameSelection(draws, selectedEntities).IsOk());
    const auto& diagnostics = pass.Unwrap()->FrameDiagnostics();
    EXPECT_EQ(diagnostics.requestedEntityCount, 1U);
    EXPECT_EQ(diagnostics.availableDrawCount, 2U);
    EXPECT_EQ(diagnostics.selectedOpaqueDrawCount, 0U);
    EXPECT_TRUE(pass.Unwrap()->FrameDraws().empty());
    pass.Unwrap()->Shutdown();
}

TEST(EditorSelectionOutline, EmptySelectionBuildsNoGpuPasses) {
    duct::tests::rendering::MockDevice device;
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << shaderLibrary.GetError().Message();
    auto pass = duct::render_overlays::EditorSelectionOutlinePass::Create(
        {.device = &device, .shaderLibrary = &shaderLibrary.Unwrap()});
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();

    duct::frame_graph::FrameGraph graph;
    duct::render::RenderOverlayFrameContext context{
        .frameGraph = graph,
        .viewportWidth = 64,
        .viewportHeight = 64,
    };
    ASSERT_TRUE(pass.Unwrap()
                    ->Build(context, duct::render::RenderOverlayPhase::SceneColorBeforeTonemap)
                    .IsOk());
    ASSERT_TRUE(pass.Unwrap()
                    ->Build(context, duct::render::RenderOverlayPhase::ViewportColorAfterTonemap)
                    .IsOk());
    EXPECT_TRUE(graph.GetBuilder().GetDeclarations().empty());
    pass.Unwrap()->Shutdown();
}

TEST(EditorSelectionOutline, SelectedDrawRejectsNonFiniteCameraMatrix) {
    duct::tests::rendering::MockDevice device;
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << shaderLibrary.GetError().Message();
    auto pass = duct::render_overlays::EditorSelectionOutlinePass::Create(
        {.device = &device, .shaderLibrary = &shaderLibrary.Unwrap()});
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();

    const duct::core::SceneEntityId selected{10, 20};
    const std::array draws{
        MakeDraw(selected, duct::render::RenderOverlayMeshKind::StaticMesh,
                 duct::render::RenderOverlaySurfaceCoverage::Opaque),
    };
    const std::array selectedEntities{selected};
    ASSERT_TRUE(pass.Unwrap()->SetFrameSelection(draws, selectedEntities).IsOk());

    duct::frame_graph::FrameGraph graph;
    duct::render::RenderOverlayFrameContext context{
        .frameGraph = graph,
        .viewportWidth = 64,
        .viewportHeight = 64,
    };
    context.viewProjectionMatrix.m[0][0] = std::numeric_limits<float>::quiet_NaN();
    auto built =
        pass.Unwrap()->Build(context, duct::render::RenderOverlayPhase::SceneColorBeforeTonemap);
    ASSERT_TRUE(built.IsErr());
    EXPECT_EQ(built.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_TRUE(graph.GetBuilder().GetDeclarations().empty());
    pass.Unwrap()->Shutdown();
}

TEST(EditorSelectionOutline, BuildDeclaresMaskBeforeTonemapAndCompositeAfterTonemap) {
    duct::tests::rendering::MockDevice device;
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << shaderLibrary.GetError().Message();
    auto pass = duct::render_overlays::EditorSelectionOutlinePass::Create(
        {.device = &device, .shaderLibrary = &shaderLibrary.Unwrap()});
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();

    const duct::core::SceneEntityId selected{10, 20};
    const std::array draws{
        MakeDraw(selected, duct::render::RenderOverlayMeshKind::StaticMesh,
                 duct::render::RenderOverlaySurfaceCoverage::Opaque),
    };
    const std::array selectedEntities{selected};
    ASSERT_TRUE(pass.Unwrap()->SetFrameSelection(draws, selectedEntities).IsOk());

    duct::frame_graph::FrameGraph graph;
    auto& builder = graph.GetBuilder();
    auto sceneColor = builder.CreateTexture({
        .width = 64,
        .height = 64,
        .usage = duct::rhi::TextureUsage::ColorAttachment,
        .format = duct::rhi::Format::R16G16B16A16_SFloat,
        .debugName = "TestSceneColor",
    });
    ASSERT_TRUE(sceneColor.IsOk()) << sceneColor.GetError().Message();
    auto sceneDepth = builder.CreateTexture({
        .width = 64,
        .height = 64,
        .usage = duct::rhi::TextureUsage::DepthStencilAttachment | duct::rhi::TextureUsage::Sampled,
        .format = duct::rhi::Format::D32_SFloat,
        .debugName = "TestSceneDepth",
    });
    ASSERT_TRUE(sceneDepth.IsOk()) << sceneDepth.GetError().Message();
    auto viewportColor = builder.CreateTexture({
        .width = 64,
        .height = 64,
        .usage = duct::rhi::TextureUsage::ColorAttachment | duct::rhi::TextureUsage::Sampled,
        .format = duct::rhi::Format::R8G8B8A8_UNorm,
        .debugName = "TestViewportColor",
    });
    ASSERT_TRUE(viewportColor.IsOk()) << viewportColor.GetError().Message();
    duct::render::RenderOverlayFrameContext context{
        .frameGraph = graph,
        .sceneColorResource = sceneColor.Unwrap(),
        .sceneDepthResource = sceneDepth.Unwrap(),
        .viewportColorResource = viewportColor.Unwrap(),
        .sceneColorFormat = duct::rhi::Format::R16G16B16A16_SFloat,
        .sceneDepthFormat = duct::rhi::Format::D32_SFloat,
        .viewportColorFormat = duct::rhi::Format::R8G8B8A8_UNorm,
        .viewportWidth = 64,
        .viewportHeight = 64,
        .frameSlot = 0,
        .framesInFlight = 2,
    };

    ASSERT_TRUE(
        builder
            .BeginPass("scene_color", duct::frame_graph::PassType::Graphics,
                       [](duct::frame_graph::ExecuteContext&) { return duct::Result<void>::Ok(); })
            .IsOk());
    ASSERT_TRUE(builder
                    .SetColorAttachment(sceneColor.Unwrap(), duct::rhi::LoadOp::Clear,
                                        duct::rhi::StoreOp::Store)
                    .IsOk());
    ASSERT_TRUE(builder
                    .SetDepthAttachment(sceneDepth.Unwrap(), duct::rhi::LoadOp::Clear,
                                        duct::rhi::StoreOp::Store)
                    .IsOk());
    ASSERT_TRUE(pass.Unwrap()
                    ->Build(context, duct::render::RenderOverlayPhase::SceneColorBeforeTonemap)
                    .IsOk());
    ASSERT_TRUE(
        builder
            .BeginPass("tonemap", duct::frame_graph::PassType::Graphics,
                       [](duct::frame_graph::ExecuteContext&) { return duct::Result<void>::Ok(); })
            .IsOk());
    ASSERT_TRUE(builder
                    .SetColorAttachment(viewportColor.Unwrap(), duct::rhi::LoadOp::Clear,
                                        duct::rhi::StoreOp::Store)
                    .IsOk());
    ASSERT_TRUE(pass.Unwrap()
                    ->Build(context, duct::render::RenderOverlayPhase::ViewportColorAfterTonemap)
                    .IsOk());
    ASSERT_TRUE(
        builder
            .BeginPass("consume_viewport", duct::frame_graph::PassType::Graphics,
                       [](duct::frame_graph::ExecuteContext&) { return duct::Result<void>::Ok(); },
                       {.hasSideEffects = true})
            .IsOk());
    ASSERT_TRUE(builder
                    .Read(viewportColor.Unwrap(), duct::rhi::ResourceState::ShaderRead,
                          duct::frame_graph::FrameAccessStage::FragmentShader,
                          duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());

    const auto& declarations = builder.GetDeclarations();
    ASSERT_EQ(declarations.size(), 5U);
    EXPECT_EQ(declarations[0].name, "scene_color");
    EXPECT_EQ(declarations[1].name, "editor_selection_mask");
    EXPECT_EQ(declarations[2].name, "tonemap");
    EXPECT_EQ(declarations[3].name, "editor_selection_outline");
    EXPECT_EQ(declarations[4].name, "consume_viewport");
    ASSERT_TRUE(graph.Compile().IsOk());

    auto physicalization = PhysicalizeTransientTextures(device, builder);
    ASSERT_TRUE(physicalization.IsOk()) << physicalization.GetError().Message();
    duct::tests::rendering::MockCommandList commandList;
    auto executed = graph.Execute(device, commandList, physicalization.Unwrap());
    ASSERT_TRUE(executed.IsOk()) << executed.GetError().Message();
    EXPECT_EQ(device.GetUpdateBindGroupCount(), 1U);
    pass.Unwrap()->Shutdown();
}
