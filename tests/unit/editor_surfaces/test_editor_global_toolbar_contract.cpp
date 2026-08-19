#include "engine/ui/editor_surfaces/editor_global_toolbar_surface.h"

#include <gtest/gtest.h>

#include <variant>

namespace duct::editor::test {

TEST(EditorGlobalToolbarContract, DefaultsToTheSceneDebugAndHundredPercentScaleModel) {
    const EditorGlobalToolbarModel model{};

    EXPECT_EQ(model.activePage, EditorWorkspacePage::Scene);
    EXPECT_EQ(model.buildConfiguration, EditorBuildConfiguration::Debug);
    EXPECT_EQ(model.uiScale, ui_runtime::UiUserScale::Percent100);
    EXPECT_FALSE(model.debugSessionActive);
    EXPECT_TRUE(model.saveDocumentAvailable);
    EXPECT_TRUE(model.undoAvailable);
    EXPECT_TRUE(model.redoAvailable);
}

TEST(EditorGlobalToolbarContract, StoresProjectedCommandAvailability) {
    const EditorGlobalToolbarModel model{
        .saveDocumentAvailable = false,
        .undoAvailable = true,
        .redoAvailable = false,
    };

    EXPECT_FALSE(model.saveDocumentAvailable);
    EXPECT_TRUE(model.undoAvailable);
    EXPECT_FALSE(model.redoAvailable);
}

TEST(EditorGlobalToolbarContract, StoresCallerOwnedShellAnchors) {
    const EditorGlobalToolbarShellAnchors anchors{
        .primaryDividerX = 190.0F,
        .primaryContentX = 204.0F,
    };

    EXPECT_FLOAT_EQ(anchors.primaryDividerX, 190.0F);
    EXPECT_FLOAT_EQ(anchors.primaryContentX, 204.0F);
}

TEST(EditorGlobalToolbarContract, StoresThemeOwnedWorkspaceTabColors) {
    const EditorGlobalToolbarStyle style{
        .raised = 0x01020304U,
        .text = 0x11121314U,
        .secondary = 0x21222324U,
        .accent = 0x31323334U,
    };

    EXPECT_EQ(style.raised, 0x01020304U);
    EXPECT_EQ(style.text, 0x11121314U);
    EXPECT_EQ(style.secondary, 0x21222324U);
    EXPECT_EQ(style.accent, 0x31323334U);
}

TEST(EditorGlobalToolbarContract, StoresEveryTypedIntentWithoutPreviewTypes) {
    const EditorGlobalToolbarResult result{
        .intents =
            {
                EditorGlobalCommandIntent{EditorGlobalCommand::SaveDocument},
                EditorSelectWorkspacePageIntent{EditorWorkspacePage::Materials},
                EditorToggleDebugSessionIntent{},
                EditorSelectBuildConfigurationIntent{EditorBuildConfiguration::Development},
                EditorSelectUiScaleIntent{ui_runtime::UiUserScale::Percent125},
            },
    };

    ASSERT_EQ(result.intents.size(), 5U);
    EXPECT_TRUE(std::holds_alternative<EditorGlobalCommandIntent>(result.intents[0]));
    EXPECT_TRUE(std::holds_alternative<EditorSelectWorkspacePageIntent>(result.intents[1]));
    EXPECT_TRUE(std::holds_alternative<EditorToggleDebugSessionIntent>(result.intents[2]));
    EXPECT_TRUE(std::holds_alternative<EditorSelectBuildConfigurationIntent>(result.intents[3]));
    EXPECT_TRUE(std::holds_alternative<EditorSelectUiScaleIntent>(result.intents[4]));
}

} // namespace duct::editor::test
