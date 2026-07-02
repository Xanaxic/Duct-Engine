#include "editor-app/app/workbench/chrome/editor_chrome_controller.h"

#include "engine/core/error/error_code.h"
#include "engine/platform/window_chrome.h"
#include "engine/ui/editor_widgets/duct_window_chrome.h"

#include <gtest/gtest.h>

#include <algorithm>

namespace {

[[nodiscard]] auto ContainsRegion(const duct::platform::WindowHitTestProvider& provider,
                                  duct::platform::WindowHitTestRegion region) -> bool {
    return std::any_of(
        provider.regions.begin(), provider.regions.end(),
        [region](const duct::platform::WindowHitTestRect& rect) { return rect.region == region; });
}

[[nodiscard]] auto FindRegion(const duct::platform::WindowHitTestProvider& provider,
                              duct::platform::WindowHitTestRegion region)
    -> const duct::platform::WindowHitTestRect* {
    const auto it =
        std::find_if(provider.regions.begin(), provider.regions.end(),
                     [region](const duct::platform::WindowHitTestRect& rect) {
                         return rect.region == region;
                     });
    return it == provider.regions.end() ? nullptr : &*it;
}

TEST(EditorChromeController, BuildsCustomChromeHitTestSnapshot) {
    duct::editor::EditorChromeController controller;
    duct::editor_widgets::DuctWindowChromeButtonStripResult strip{
        .titleBarRect = duct::editor_widgets::DuctWindowChromeRect{
            .x = 0.0F, .y = 0.0F, .width = 1280.0F, .height = 32.0F},
        .buttonStripRect = duct::editor_widgets::DuctWindowChromeRect{
            .x = 1142.0F, .y = 0.0F, .width = 138.0F, .height = 32.0F},
        .minimizeButtonRect = duct::editor_widgets::DuctWindowChromeRect{
            .x = 1142.0F, .y = 0.0F, .width = 46.0F, .height = 32.0F},
        .maximizeButtonRect = duct::editor_widgets::DuctWindowChromeRect{
            .x = 1188.0F, .y = 0.0F, .width = 46.0F, .height = 32.0F},
        .closeButtonRect = duct::editor_widgets::DuctWindowChromeRect{
            .x = 1234.0F, .y = 0.0F, .width = 46.0F, .height = 32.0F},
    };

    const auto provider = controller.BuildHitTestProvider(1280, strip);

    EXPECT_EQ(provider.fallbackTitleBarHeight, 32);
    EXPECT_EQ(provider.fallbackResizeBorder, 6);
    EXPECT_TRUE(ContainsRegion(provider, duct::platform::WindowHitTestRegion::Caption));
    EXPECT_TRUE(ContainsRegion(provider, duct::platform::WindowHitTestRegion::MinimizeButton));
    EXPECT_TRUE(ContainsRegion(provider, duct::platform::WindowHitTestRegion::MaximizeButton));
    EXPECT_TRUE(ContainsRegion(provider, duct::platform::WindowHitTestRegion::CloseButton));
    const auto* close = FindRegion(provider, duct::platform::WindowHitTestRegion::CloseButton);
    ASSERT_NE(close, nullptr);
    EXPECT_EQ(close->rect.x, 1234);
    EXPECT_EQ(close->rect.y, 6);
    EXPECT_EQ(close->rect.width, 46);
    EXPECT_EQ(close->rect.height, 26);
}

TEST(EditorChromeController, WindowChromeButtonStripRejectsMissingImGuiContext) {
    auto result = duct::editor_widgets::DuctWindowChromeButtonStrip(
        duct::editor_widgets::DuctWindowChromeButtonStripDesc{.logicalWidth = 1280});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

} // namespace
