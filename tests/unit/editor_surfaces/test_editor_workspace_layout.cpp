#include "engine/ui/editor_surfaces/editor_workspace_layout.h"

#include <gtest/gtest.h>

namespace {

using namespace duct::editor;

[[nodiscard]] auto AuthoredLayout() -> EditorWorkspaceLayout {
    return {
        .workspaceBackground = {0.0F, 78.0F, 2560.0F, 1292.0F},
        .contextToolbar = {4.0F, 79.0F, 2552.0F, 31.0F},
        .toolRail = {4.0F, 112.0F, 33.0F, 1232.0F},
        .contextDeck = {41.0F, 112.0F, 226.0F, 1232.0F},
        .viewport = {271.0F, 112.0F, 1951.0F, 1199.0F},
        .viewportCells = {},
        .viewportToolbar = {271.0F, 112.0F, 1951.0F, 28.0F},
        .primarySidePanel = {2226.0F, 112.0F, 330.0F, 392.0F},
        .sidePanelSplitter = {2226.0F, 504.0F, 330.0F, 4.0F},
        .secondarySidePanel = {2226.0F, 508.0F, 330.0F, 836.0F},
        .workTray = {271.0F, 1315.0F, 1951.0F, 29.0F},
        .statusBar = {0.0F, 1370.0F, 2560.0F, 22.0F},
    };
}

TEST(EditorWorkspaceLayout, PreservesAuthoredRegionsWhenSceneDeckIsOpen) {
    auto result =
        ResolveEditorWorkspaceLayout(AuthoredLayout(), EditorWorkspacePage::Scene, true, 2.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FLOAT_EQ(result.Unwrap().contextDeck.width, 226.0F);
    EXPECT_FLOAT_EQ(result.Unwrap().viewport.x, 271.0F);
    EXPECT_FLOAT_EQ(result.Unwrap().viewport.width, 1951.0F);
    EXPECT_FLOAT_EQ(result.Unwrap().workTray.x, 271.0F);
}

TEST(EditorWorkspaceLayout, ReclaimsCollapsedSceneDeckAndRebuildsQuadCells) {
    auto result =
        ResolveEditorWorkspaceLayout(AuthoredLayout(), EditorWorkspacePage::Scene, false, 2.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.contextDeck.width, 0.0F);
    EXPECT_FLOAT_EQ(layout.viewport.x, 41.0F);
    EXPECT_FLOAT_EQ(layout.viewport.width, 2181.0F);
    EXPECT_FLOAT_EQ(layout.workTray.x, 41.0F);
    EXPECT_FLOAT_EQ(layout.workTray.width, 2181.0F);
    EXPECT_FLOAT_EQ(layout.viewportCells[0].width, 1089.5F);
    EXPECT_FLOAT_EQ(layout.viewportCells[1].x, 1132.5F);
    EXPECT_FLOAT_EQ(layout.viewportCells[3].x + layout.viewportCells[3].width,
                    layout.viewport.x + layout.viewport.width);
}

TEST(EditorWorkspaceLayout, DoesNotCollapseDeckForOtherPages) {
    auto result =
        ResolveEditorWorkspaceLayout(AuthoredLayout(), EditorWorkspacePage::Materials, false, 2.0F);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FLOAT_EQ(result.Unwrap().contextDeck.width, 226.0F);
    EXPECT_FLOAT_EQ(result.Unwrap().viewport.x, 271.0F);
}

TEST(EditorWorkspaceLayout, RejectsInvalidAuthoredGeometryAndGap) {
    auto invalid = AuthoredLayout();
    invalid.contextToolbar.width = 0.0F;
    EXPECT_TRUE(
        ResolveEditorWorkspaceLayout(invalid, EditorWorkspacePage::Scene, true, 2.0F).IsErr());
    EXPECT_TRUE(
        ResolveEditorWorkspaceLayout(AuthoredLayout(), EditorWorkspacePage::Scene, true, -1.0F)
            .IsErr());
}

} // namespace
