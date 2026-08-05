#include "engine/ui/editor_surfaces/editor_workspace_surface.h"

#include <gtest/gtest.h>

#include <array>
#include <variant>

namespace {

using namespace duct::editor;

constexpr std::array kCategories{
    EditorMaterialNodeCategoryModel{.label = "Surface", .count = "3"},
};
constexpr std::array kNodes{
    EditorMaterialNodeModel{.stableId = "texture",
                            .title = "Texture",
                            .subtitle = "Color",
                            .status = "Ready",
                            .type = "Texture",
                            .preview = "Texture"},
    EditorMaterialNodeModel{.stableId = "multiply",
                            .title = "Multiply",
                            .subtitle = "Math",
                            .status = "Ready",
                            .type = "Math",
                            .preview = "Multiply"},
    EditorMaterialNodeModel{.stableId = "output",
                            .title = "Output",
                            .subtitle = "Material",
                            .status = "Ready",
                            .type = "Output",
                            .preview = "Output"},
};
constexpr std::array kParameters{
    EditorMaterialParameterModel{.label = "Roughness", .value = "0.42"},
};
constexpr std::array kFolders{
    EditorAssetBrowserFolderModel{.stableId = "content", .label = "Content"},
};
constexpr std::array kConsoleContexts{
    EditorConsoleContextModel{.stableId = "editor", .label = "Editor"},
};
constexpr std::array kOutputChannels{
    EditorOutputLogChannelModel{.stableId = "all", .label = "All", .allChannels = true},
};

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

[[nodiscard]] auto ValidDesc() -> EditorWorkspaceSurfaceDesc {
    return {
        .layout = AuthoredLayout(),
        .page = EditorWorkspaceMaterialPage{.model = {.materialName = "M_PaintedSteel_Worn",
                                                      .toolbarStatus = "Surface",
                                                      .compileStatus = "0 Errors",
                                                      .graphStats = "3 Nodes",
                                                      .domain = "Surface",
                                                      .blendMode = "Opaque",
                                                      .selectedNodeId = "output",
                                                      .nodeCategories = kCategories,
                                                      .nodes = kNodes,
                                                      .parameters = kParameters}},
        .workTray =
            {.model = {.tray = {.activeTab = EditorWorkTrayTab::AssetBrowser,
                                .preferredDrawerHeight = 300.0F,
                                .open = false},
                       .assetBrowser = {.folders = kFolders, .currentFolderId = "content"},
                       .console = {.contexts = kConsoleContexts, .activeContextId = "editor"},
                       .outputLog = {.channels = kOutputChannels, .activeChannelId = "all"}}},
        .statusBar = {.model = {.readinessLabel = "Editor Ready"}},
        .metrics = {.viewportCellGap = 2.0F, .sceneRightStackRounding = 3.0F},
    };
}

TEST(EditorWorkspaceSurfaceContract, DerivesTheActivePageFromItsContentVariant) {
    EXPECT_EQ(EditorWorkspacePageOf(EditorWorkspaceScenePage{}), EditorWorkspacePage::Scene);
    EXPECT_EQ(EditorWorkspacePageOf(EditorWorkspaceMaterialPage{}), EditorWorkspacePage::Materials);
    EXPECT_EQ(EditorWorkspacePageOf(EditorWorkspaceAnimationPage{}),
              EditorWorkspacePage::Animation);
    EXPECT_EQ(EditorWorkspacePageOf(EditorWorkspaceProfilerPage{}), EditorWorkspacePage::Profiler);
}

TEST(EditorWorkspaceSurfaceContract, AcceptsOneLogicalLayoutAndCompleteStableRegions) {
    auto result = ValidateEditorWorkspaceSurface(ValidDesc());

    EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
}

TEST(EditorWorkspaceSurfaceContract, RejectsInvalidRootProjectionMetrics) {
    auto desc = ValidDesc();
    desc.uiScale = 0.0F;

    EXPECT_TRUE(ValidateEditorWorkspaceSurface(desc).IsErr());
}

TEST(EditorWorkspaceSurfaceContract, AggregatesOwningPageAndWorkTrayIntents) {
    EditorWorkspaceSurfaceResult result{
        .intents = {
            EditorMaterialWorkspaceIntent{
                EditorSetMaterialWorkspaceToolIntent{EditorMaterialWorkspaceTool::Connect}},
            EditorWorkTrayRegionIntent{
                EditorWorkTrayIntent{EditorSetWorkTrayTabIntent{EditorWorkTrayTab::Console}}},
        }};

    ASSERT_EQ(result.intents.size(), 2U);
    EXPECT_TRUE(std::holds_alternative<EditorMaterialWorkspaceIntent>(result.intents[0]));
    EXPECT_TRUE(std::holds_alternative<EditorWorkTrayRegionIntent>(result.intents[1]));
}

} // namespace
