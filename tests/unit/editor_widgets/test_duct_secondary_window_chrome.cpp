#include "engine/ui/editor_widgets/duct_secondary_window_chrome.h"

#include <gtest/gtest.h>

namespace {

using namespace duct::editor_widgets;

TEST(DuctSecondaryWindowChrome, WorkspaceAndToolExposeDifferentActionGeometry) {
    const auto workspace = BuildDuctSecondaryWindowChromeLayout(DuctSecondaryWindowChromeLayoutDesc{
        .kind = DuctSecondaryWindowChromeKind::Workspace,
        .logicalWidth = 960,
        .titleBarHeight = 32,
        .buttonWidth = 46,
    });
    const auto tool = BuildDuctSecondaryWindowChromeLayout(DuctSecondaryWindowChromeLayoutDesc{
        .kind = DuctSecondaryWindowChromeKind::Tool,
        .logicalWidth = 960,
        .titleBarHeight = 32,
        .buttonWidth = 46,
    });

    ASSERT_TRUE(workspace.IsOk()) << workspace.GetError().Message();
    ASSERT_TRUE(tool.IsOk()) << tool.GetError().Message();
    EXPECT_TRUE(workspace.Unwrap().minimizeButtonRect.has_value());
    EXPECT_FALSE(workspace.Unwrap().returnAllButtonRect.has_value());
    EXPECT_FALSE(tool.Unwrap().minimizeButtonRect.has_value());
    EXPECT_TRUE(tool.Unwrap().returnAllButtonRect.has_value());
    EXPECT_FLOAT_EQ(workspace.Unwrap().maximizeButtonRect.x, 868.0F);
    EXPECT_FLOAT_EQ(tool.Unwrap().maximizeButtonRect.x, 868.0F);
    EXPECT_FLOAT_EQ(workspace.Unwrap().closeButtonRect.x, 914.0F);
    EXPECT_FLOAT_EQ(tool.Unwrap().closeButtonRect.x, 914.0F);
}

TEST(DuctSecondaryWindowChrome, ActiveStateUsesExistingThemeRolesWithoutNewColors) {
    const auto active = ResolveDuctSecondaryWindowChromeVisualRoles(true);
    const auto inactive = ResolveDuctSecondaryWindowChromeVisualRoles(false);

    EXPECT_EQ(active.background, duct::ui_theme::UiColorRole::SurfaceChrome);
    EXPECT_EQ(inactive.background, duct::ui_theme::UiColorRole::SurfaceChrome);
    EXPECT_EQ(active.title, duct::ui_theme::UiColorRole::TextPrimary);
    EXPECT_EQ(inactive.title, duct::ui_theme::UiColorRole::TextSecondary);
    EXPECT_EQ(active.divider, duct::ui_theme::UiColorRole::Divider);
    EXPECT_EQ(inactive.divider, duct::ui_theme::UiColorRole::Divider);
}

TEST(DuctSecondaryWindowChrome, RejectsChromeThatCannotFitItsControls) {
    const auto result = BuildDuctSecondaryWindowChromeLayout(DuctSecondaryWindowChromeLayoutDesc{
        .kind = DuctSecondaryWindowChromeKind::Workspace,
        .logicalWidth = 100,
        .titleBarHeight = 32,
        .buttonWidth = 46,
    });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

} // namespace
