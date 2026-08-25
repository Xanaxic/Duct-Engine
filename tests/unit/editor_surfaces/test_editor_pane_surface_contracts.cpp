#include "engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h"
#include "engine/ui/editor_surfaces/editor_toolbox_surface.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <array>
#include <string_view>

namespace {

using namespace duct::editor;

constexpr std::array kViewportCells{
    EditorSceneViewportCellModel{"perspective", "Perspective"},
    EditorSceneViewportCellModel{"top", "Top"},
    EditorSceneViewportCellModel{"front", "Front"},
    EditorSceneViewportCellModel{"side", "Side"},
};
constexpr std::array<std::string_view, 3> kStats{"144 FPS", "2.84 M tris", "1,126 draws"};

[[nodiscard]] auto ContextDecks()
    -> std::array<EditorSceneContextDeckModel, kEditorSceneToolCount> {
    return {
        EditorSceneContextDeckModel{.content = EditorSceneSelectDeckModel{}},
        EditorSceneContextDeckModel{
            .content = EditorSceneTransformDeckModel{.tool = EditorSceneTool::Move}},
        EditorSceneContextDeckModel{
            .content = EditorSceneTransformDeckModel{.tool = EditorSceneTool::Rotate}},
        EditorSceneContextDeckModel{
            .content = EditorSceneTransformDeckModel{.tool = EditorSceneTool::Scale}},
        EditorSceneContextDeckModel{
            .content = EditorSceneTransformDeckModel{.tool = EditorSceneTool::Transform}},
        EditorSceneContextDeckModel{
            .content = EditorSceneTransformDeckModel{.tool = EditorSceneTool::Pivot}},
        EditorSceneContextDeckModel{.content = EditorSceneCreateDeckModel{}},
    };
}

TEST(EditorPaneSurfaceContracts, ToolboxOwnsExpandedAndRailOnlyGeometry) {
    EditorToolboxSurfaceDesc desc{
        .contentRect = {{0.0F, 0.0F}, {320.0F, 700.0F}},
        .model = {.selectedTool = EditorSceneTool::Select,
                  .contextDeckOpen = true,
                  .contextDecks = ContextDecks()},
        .uiScale = duct::test::MakeUiLayoutScale(),
    };
    EXPECT_TRUE(ValidateEditorToolbox(desc).IsOk());

    desc.model.contextDeckOpen = false;
    desc.contentRect.max.x = 40.0F;
    EXPECT_TRUE(ValidateEditorToolbox(desc).IsOk());

    desc.contentRect.max.x = 32.5F;
    EXPECT_TRUE(ValidateEditorToolbox(desc).IsOk());

    desc.contentRect.max.x = 31.9F;
    EXPECT_TRUE(ValidateEditorToolbox(desc).IsOk());

    // An expanded deck can be requested before native docking has materialized its preferred
    // width. The draw path keeps the rail and skips deck controls until this minimum is reached.
    desc.model.contextDeckOpen = true;
    EXPECT_TRUE(ValidateEditorToolbox(desc).IsOk());

    desc.metrics.minimumContextDeckWidth = 0.0F;
    EXPECT_TRUE(ValidateEditorToolbox(desc).IsErr());
}

TEST(EditorPaneSurfaceContracts, ToolboxRailColumnStaysPutWhenTheContextDeckOpens) {
    EditorToolboxSurfaceDesc desc{
        .contentRect = {{12.0F, 8.0F}, {52.0F, 708.0F}},
        .model = {.selectedTool = EditorSceneTool::Select,
                  .contextDeckOpen = false,
                  .contextDecks = ContextDecks()},
        .uiScale = duct::test::MakeUiLayoutScale(),
    };
    const auto collapsedRail = EditorToolboxToolRailRect(desc);
    EXPECT_FLOAT_EQ(collapsedRail.min.x, 12.0F);
    EXPECT_FLOAT_EQ(collapsedRail.max.x, 52.0F);

    desc.model.contextDeckOpen = true;
    desc.contentRect.max.x = 332.0F;
    const auto expandedRail = EditorToolboxToolRailRect(desc);
    EXPECT_FLOAT_EQ(expandedRail.min.x, collapsedRail.min.x);
    EXPECT_FLOAT_EQ(expandedRail.max.x, collapsedRail.max.x);
    EXPECT_FLOAT_EQ(EditorToolboxContextDeckRect(desc).min.x, expandedRail.max.x);

    desc.uiScale = duct::test::MakeUiLayoutScale(duct::ui_runtime::UiUserScale::Percent150);
    const auto scaledRail = EditorToolboxToolRailRect(desc);
    EXPECT_FLOAT_EQ(scaledRail.min.x, 12.0F);
    EXPECT_FLOAT_EQ(scaledRail.max.x, 72.0F);
}

TEST(EditorPaneSurfaceContracts, ViewportDerivesItsLayoutFromThePaneContentRect) {
    EditorSceneViewportPaneDesc desc{
        .contentRect = {{100.0F, 80.0F}, {1100.0F, 700.0F}},
        .model = {.cells = kViewportCells,
                  .activeCellId = "perspective",
                  .stats = kStats,
                  .toolLabel = "SELECT",
                  .coordinateSummary = "OBJECT · WORLD"},
        .uiScale = duct::test::MakeUiLayoutScale(),
    };
    EXPECT_TRUE(ValidateEditorSceneViewportPane(desc).IsOk());

    desc.model.layoutMode = EditorSceneViewportLayoutMode::Quad;
    EXPECT_TRUE(ValidateEditorSceneViewportPane(desc).IsOk());

    desc.texture = EditorSceneViewportTextureSlot{
        .state = EditorSceneViewportTextureState::Valid,
    };
    EXPECT_TRUE(ValidateEditorSceneViewportPane(desc).IsErr());
}

} // namespace
