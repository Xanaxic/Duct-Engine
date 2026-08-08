#include "engine/ui/editor_surfaces/editor_scene_workspace_surface.h"

#include <gtest/gtest.h>

#include <array>
#include <string_view>
#include <variant>

namespace {

using namespace duct::editor;

constexpr std::array kViewportCells{
    EditorSceneViewportCellModel{"perspective", "Perspective"},
    EditorSceneViewportCellModel{"top", "Top"},
    EditorSceneViewportCellModel{"front", "Front"},
    EditorSceneViewportCellModel{"side", "Side"},
};
constexpr std::array<std::string_view, 3> kStats{"144 FPS", "2.84 M tris", "1,126 draws"};
constexpr std::array kHierarchyRows{
    EditorSceneHierarchyRowModel{.key = EditorUiKey{1},
                                 .label = "Root",
                                 .kind = EditorSceneHierarchyRowKind::SceneRoot,
                                 .expandable = true,
                                 .expanded = true},
};
const std::array<EditorInspectorRowModel, 1> kInspectorRows{
    EditorInspectorTextRowModel{.label = "Value", .value = "1"},
};
const std::array kInspectorSections{
    EditorInspectorSectionModel{.key = EditorUiKey{2},
                                .title = "SECTION",
                                .bodySurfaceHeight = 40.0F,
                                .rows = kInspectorRows},
};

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

[[nodiscard]] auto ValidDesc() -> EditorSceneWorkspaceDesc {
    return {
        .layout = {.contextToolbar = {{0.0F, 0.0F}, {1200.0F, 31.0F}},
                   .toolRail = {{0.0F, 35.0F}, {33.0F, 700.0F}},
                   .contextDeck = {{37.0F, 35.0F}, {263.0F, 700.0F}},
                   .viewport = {.viewport = {{267.0F, 35.0F}, {900.0F, 700.0F}},
                                .cells = {{{{267.0F, 35.0F}, {582.5F, 366.5F}},
                                           {{584.5F, 35.0F}, {900.0F, 366.5F}},
                                           {{267.0F, 368.5F}, {582.5F, 700.0F}},
                                           {{584.5F, 368.5F}, {900.0F, 700.0F}}}},
                                .occludedBottom = 650.0F},
                   .hierarchy = {{904.0F, 35.0F}, {1200.0F, 300.0F}},
                   .inspector = {{904.0F, 304.0F}, {1200.0F, 700.0F}},
                   .contextDeckHeaderHeight = 28.0F},
        .model = {.selectedTool = EditorSceneTool::Select,
                  .contextDeckOpen = true,
                  .contextDecks = ContextDecks(),
                  .viewport = {.cells = kViewportCells,
                               .activeCellId = "perspective",
                               .stats = kStats,
                               .toolLabel = "SELECT",
                               .coordinateSummary = "OBJECT · WORLD"},
                  .hierarchy = {.rows = kHierarchyRows},
                  .inspector = {.identity = {.name = "Object",
                                             .typeLabel = "Static Mesh Actor",
                                             .status = "Static"},
                                .sections = kInspectorSections}},
    };
}

TEST(EditorSceneWorkspaceContract, AcceptsOneTypedModelForTheCompleteScenePage) {
    auto desc = ValidDesc();
    auto valid = ValidateEditorSceneWorkspace(desc);
    ASSERT_TRUE(valid.IsOk()) << valid.GetError().Message();

    desc.model.contextDecks[3] = EditorSceneContextDeckModel{
        .content = EditorSceneTransformDeckModel{.tool = EditorSceneTool::Move}};
    EXPECT_TRUE(ValidateEditorSceneWorkspace(desc).IsErr());
}

TEST(EditorSceneWorkspaceContract, OwnsTheCanonicalSceneToolLabels) {
    constexpr std::array<std::string_view, kEditorSceneToolCount> kExpected{
        "Select", "Move", "Rotate", "Scale", "Transform", "Pivot", "Create"};
    for (std::size_t index = 0; index < kExpected.size(); ++index) {
        auto label = EditorSceneWorkspaceToolLabel(*EditorSceneToolFromIndex(index));
        ASSERT_TRUE(label.IsOk()) << label.GetError().Message();
        EXPECT_EQ(label.Unwrap(), kExpected[index]);
    }
}

TEST(EditorSceneWorkspaceContract, AggregatesOwningChildIntentsWithoutPreviewTypes) {
    EditorSceneWorkspaceResult result{
        .intents = {
            EditorSelectSceneToolIntent{EditorSceneTool::Move},
            EditorSetSceneContextDeckOpenIntent{false},
            EditorSceneHierarchyIntent{EditorSetSceneHierarchyFilterIntent{"mesh"}},
            EditorInspectorIntent{EditorSetInspectorSectionExpandedIntent{EditorUiKey{41}, false}},
        }};

    ASSERT_EQ(result.intents.size(), 4U);
    EXPECT_TRUE(std::holds_alternative<EditorSelectSceneToolIntent>(result.intents[0]));
    const auto& hierarchy = std::get<EditorSceneHierarchyIntent>(result.intents[2]);
    EXPECT_EQ(std::get<EditorSetSceneHierarchyFilterIntent>(hierarchy).filter, "mesh");
}

} // namespace
