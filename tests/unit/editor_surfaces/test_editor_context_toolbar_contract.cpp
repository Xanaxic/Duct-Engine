#include "engine/ui/editor_surfaces/editor_context_toolbar_surface.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <variant>

namespace duct::editor::test {

TEST(EditorContextToolbarContract, DefaultsToTheSceneSelectModel) {
    const SceneContextToolbarModel model{};

    EXPECT_EQ(model.selectedTool, SceneTool::Select);
    EXPECT_EQ(model.coordinateSpace, CoordinateSpace::World);
    EXPECT_EQ(model.pivotPoint, PivotPoint::Median);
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
    const PageContextToolbarDesc desc{
        .uiScale = duct::test::MakeLayoutScale(),
    };

    EXPECT_EQ(desc.page, WorkspacePage::Materials);
    EXPECT_EQ(desc.activeMode, 0U);
    EXPECT_TRUE(desc.interactionEnabled);
}

TEST(EditorContextToolbarContract, StoresEveryTypedIntentWithoutPreviewTypes) {
    const ContextToolbarResult result{
        .intents =
            {
                ActivateObjectModeIntent{},
                SelectCoordinateSpaceIntent{CoordinateSpace::Local},
                SelectPivotPointIntent{PivotPoint::Active},
                SetGridSizeIntent{2U},
                SetAngleStepIntent{4U},
                ToggleSceneContextOptionIntent{SceneContextOption::SurfaceSnap},
                SelectPageModeIntent{WorkspacePage::Profiler, 2U},
            },
    };

    ASSERT_EQ(result.intents.size(), 7U);
    EXPECT_TRUE(std::holds_alternative<ActivateObjectModeIntent>(result.intents[0]));
    EXPECT_TRUE(std::holds_alternative<SelectCoordinateSpaceIntent>(result.intents[1]));
    EXPECT_TRUE(std::holds_alternative<SelectPivotPointIntent>(result.intents[2]));
    EXPECT_TRUE(std::holds_alternative<SetGridSizeIntent>(result.intents[3]));
    EXPECT_TRUE(std::holds_alternative<SetAngleStepIntent>(result.intents[4]));
    EXPECT_TRUE(std::holds_alternative<ToggleSceneContextOptionIntent>(result.intents[5]));
    EXPECT_TRUE(std::holds_alternative<SelectPageModeIntent>(result.intents[6]));
}

} // namespace duct::editor::test
