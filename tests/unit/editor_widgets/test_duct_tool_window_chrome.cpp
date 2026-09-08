#include "engine/ui/editor_widgets/duct_tool_window_chrome.h"

#include "engine/ui/dgui/dgui_frame.h"

#include <gtest/gtest.h>

namespace {

using namespace duct::editor_widgets;

TEST(DuctToolWindowChrome, ExposesTitleMaximizeAndCloseGeometry) {
    const auto result = BuildToolWindowChromeLayout(ToolWindowChromeLayoutDesc{
        .logicalWidth = 960,
    });

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& layout = result.Unwrap();
    ASSERT_TRUE(layout.maximizeButtonRect.has_value());
    ASSERT_TRUE(layout.closeButtonRect.has_value());
    ASSERT_TRUE(layout.titleRect.has_value());
    EXPECT_FLOAT_EQ(layout.maximizeButtonRect->x, 888.0F);
    EXPECT_FLOAT_EQ(layout.closeButtonRect->x, 924.0F);
    EXPECT_FLOAT_EQ(layout.titleRect->width, 868.0F);
}

TEST(DuctToolWindowChrome, UsesCompactMetricsAndKeepsAFullTitleLane) {
    const auto tool = BuildToolWindowChromeLayout(ToolWindowChromeLayoutDesc{
        .logicalWidth = 320,
        .titleBarHeight = kToolWindowChromeHeight,
        .buttonWidth = kToolWindowControlWidth,
    });

    ASSERT_TRUE(tool.IsOk()) << tool.GetError().Message();
    ASSERT_TRUE(tool.Unwrap().titleRect.has_value());
    EXPECT_FLOAT_EQ(tool.Unwrap().titleBarRect.height, 28.0F);
    EXPECT_FLOAT_EQ(tool.Unwrap().titleRect->width, 228.0F);
    EXPECT_FLOAT_EQ(tool.Unwrap().maximizeButtonRect->width, 36.0F);
    EXPECT_FLOAT_EQ(tool.Unwrap().closeButtonRect->width, 36.0F);
}

TEST(DuctToolWindowChrome, ActiveStateUsesExistingThemeRolesWithoutNewColors) {
    const auto active = ResolveToolWindowChromeVisualRoles(true);
    const auto inactive = ResolveToolWindowChromeVisualRoles(false);

    EXPECT_EQ(active.background, duct::ui_theme::UiColorRole::SurfaceChrome);
    EXPECT_EQ(inactive.background, duct::ui_theme::UiColorRole::SurfaceChrome);
    EXPECT_EQ(active.title, duct::ui_theme::UiColorRole::TextPrimary);
    EXPECT_EQ(inactive.title, duct::ui_theme::UiColorRole::TextSecondary);
    EXPECT_EQ(active.divider, duct::ui_theme::UiColorRole::Divider);
    EXPECT_EQ(inactive.divider, duct::ui_theme::UiColorRole::Divider);
}

TEST(DuctToolWindowChrome, CriticalWidthKeepsValidGeometryAndDropsOptionalControls) {
    const auto result = BuildToolWindowChromeLayout(ToolWindowChromeLayoutDesc{
        .logicalWidth = 72,
    });

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& layout = result.Unwrap();
    EXPECT_FALSE(layout.titleRect.has_value());
    ASSERT_TRUE(layout.maximizeButtonRect.has_value());
    ASSERT_TRUE(layout.closeButtonRect.has_value());
    EXPECT_FLOAT_EQ(layout.maximizeButtonRect->x, 0.0F);
    EXPECT_FLOAT_EQ(layout.closeButtonRect->x, 36.0F);
}

TEST(DuctToolWindowChrome, ExtremelyNarrowWidthRemainsAValidTitleBar) {
    const auto result = BuildToolWindowChromeLayout(ToolWindowChromeLayoutDesc{
        .logicalWidth = 1,
    });

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.titleBarRect.width, 1.0F);
    EXPECT_FALSE(layout.titleRect.has_value());
    EXPECT_FALSE(layout.maximizeButtonRect.has_value());
    EXPECT_FALSE(layout.closeButtonRect.has_value());
}

TEST(DuctToolWindowChrome, CanvasContractCarriesExplicitChromeRect) {
    duct::dgui::Canvas inactiveCanvas;
    const duct::dgui::Frame inactiveFrame;
    const auto result = ToolWindowChrome(
        inactiveFrame.Context(), inactiveCanvas,
        ToolWindowChromeDesc{
            .id = {.value = "test.tool_window.chrome"},
            .rect = {.min = {.x = 0.0F, .y = 0.0F}, .max = {.x = 960.0F, .y = 28.0F}},
            .layout = ToolWindowChromeLayoutDesc{.logicalWidth = 960},
            .title = "Tool Window",
        });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

} // namespace
