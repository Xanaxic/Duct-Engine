#include "engine/ui/editor_surfaces/editor_global_toolbar_surface.h"

#include <gtest/gtest.h>

#include <variant>

namespace duct::editor::test {

TEST(EditorGlobalToolbarContract, DefaultsToTheSceneDebugAndHundredPercentScaleModel) {
    const GlobalToolbarModel model{};

    EXPECT_EQ(model.activePage, WorkspacePage::Scene);
    EXPECT_EQ(model.buildConfiguration, BuildConfiguration::Debug);
    EXPECT_EQ(model.uiScale, ui_runtime::UiUserScale::Percent100);
    EXPECT_FALSE(model.debugSessionActive);
    EXPECT_TRUE(model.saveDocumentAvailable);
    EXPECT_TRUE(model.undoAvailable);
    EXPECT_TRUE(model.redoAvailable);
}

TEST(EditorGlobalToolbarContract, StoresProjectedCommandAvailability) {
    const GlobalToolbarModel model{
        .saveDocumentAvailable = false,
        .undoAvailable = true,
        .redoAvailable = false,
    };

    EXPECT_FALSE(model.saveDocumentAvailable);
    EXPECT_TRUE(model.undoAvailable);
    EXPECT_FALSE(model.redoAvailable);
}

TEST(EditorGlobalToolbarContract, StoresCallerOwnedShellAnchors) {
    const GlobalToolbarShellAnchors anchors{
        .primaryDividerX = 190.0F,
        .primaryContentX = 204.0F,
    };

    EXPECT_FLOAT_EQ(anchors.primaryDividerX, 190.0F);
    EXPECT_FLOAT_EQ(anchors.primaryContentX, 204.0F);
}

TEST(EditorGlobalToolbarContract, StoresThemeOwnedWorkspaceTabColors) {
    const GlobalToolbarStyle style{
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
    const GlobalToolbarResult result{
        .intents =
            {
                GlobalCommandIntent{GlobalCommand::SaveDocument},
                SelectWorkspacePageIntent{WorkspacePage::Materials},
                ToggleDebugSessionIntent{},
                SelectBuildConfigurationIntent{BuildConfiguration::Development},
                SelectUiScaleIntent{ui_runtime::UiUserScale::Percent125},
            },
    };

    ASSERT_EQ(result.intents.size(), 5U);
    EXPECT_TRUE(std::holds_alternative<GlobalCommandIntent>(result.intents[0]));
    EXPECT_TRUE(std::holds_alternative<SelectWorkspacePageIntent>(result.intents[1]));
    EXPECT_TRUE(std::holds_alternative<ToggleDebugSessionIntent>(result.intents[2]));
    EXPECT_TRUE(std::holds_alternative<SelectBuildConfigurationIntent>(result.intents[3]));
    EXPECT_TRUE(std::holds_alternative<SelectUiScaleIntent>(result.intents[4]));
}

} // namespace duct::editor::test
