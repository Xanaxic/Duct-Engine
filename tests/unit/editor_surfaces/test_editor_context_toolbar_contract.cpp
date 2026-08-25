#include "engine/ui/editor_surfaces/editor_context_toolbar_surface.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <variant>

namespace duct::editor::test {

TEST(EditorContextToolbarContract, DefaultsToTheSceneSelectModel) {
    const EditorSceneContextToolbarModel model{};

    EXPECT_EQ(model.selectedTool, EditorSceneTool::Select);
    EXPECT_EQ(model.coordinateSpace, EditorCoordinateSpace::World);
    EXPECT_EQ(model.pivotMode, EditorPivotMode::Pivot);
    EXPECT_EQ(model.gridSizeIndex, 1U);
    EXPECT_EQ(model.angleStepIndex, 3U);
    EXPECT_TRUE(model.objectModeActive);
    EXPECT_TRUE(model.gridSnap);
    EXPECT_TRUE(model.angleSnap);
    EXPECT_FALSE(model.vertexSnap);
    EXPECT_FALSE(model.surfaceSnap);
    EXPECT_FALSE(model.lockSelection);
}

TEST(EditorContextToolbarContract, DefaultsPageToolbarToMaterialsGraph) {
    const EditorPageContextToolbarDesc desc{
        .uiScale = duct::test::MakeUiLayoutScale(),
    };

    EXPECT_EQ(desc.page, EditorWorkspacePage::Materials);
    EXPECT_EQ(desc.activeMode, 0U);
    EXPECT_TRUE(desc.interactionEnabled);
}

TEST(EditorContextToolbarContract, StoresEveryTypedIntentWithoutPreviewTypes) {
    const EditorContextToolbarResult result{
        .intents =
            {
                EditorActivateObjectModeIntent{},
                EditorSelectCoordinateSpaceIntent{EditorCoordinateSpace::Local},
                EditorSelectPivotModeIntent{EditorPivotMode::Center},
                EditorSetGridSizeIntent{2U},
                EditorSetAngleStepIntent{4U},
                EditorToggleSceneContextOptionIntent{EditorSceneContextOption::SurfaceSnap},
                EditorSelectPageModeIntent{EditorWorkspacePage::Profiler, 2U},
            },
    };

    ASSERT_EQ(result.intents.size(), 7U);
    EXPECT_TRUE(std::holds_alternative<EditorActivateObjectModeIntent>(result.intents[0]));
    EXPECT_TRUE(std::holds_alternative<EditorSelectCoordinateSpaceIntent>(result.intents[1]));
    EXPECT_TRUE(std::holds_alternative<EditorSelectPivotModeIntent>(result.intents[2]));
    EXPECT_TRUE(std::holds_alternative<EditorSetGridSizeIntent>(result.intents[3]));
    EXPECT_TRUE(std::holds_alternative<EditorSetAngleStepIntent>(result.intents[4]));
    EXPECT_TRUE(std::holds_alternative<EditorToggleSceneContextOptionIntent>(result.intents[5]));
    EXPECT_TRUE(std::holds_alternative<EditorSelectPageModeIntent>(result.intents[6]));
}

} // namespace duct::editor::test
