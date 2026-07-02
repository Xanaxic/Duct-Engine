#include "editor-app/app/workbench/chrome/editor_chrome_controller.h"

#include "engine/platform/window_chrome.h"

#include <gtest/gtest.h>

#include <algorithm>

namespace {

[[nodiscard]] auto ContainsRegion(const duct::platform::WindowHitTestProvider& provider,
                                  duct::platform::WindowHitTestRegion region) -> bool {
    return std::any_of(provider.regions.begin(), provider.regions.end(),
                       [region](const duct::platform::WindowHitTestRect& rect) {
                           return rect.region == region;
                       });
}

TEST(EditorChromeController, BuildsCustomChromeHitTestSnapshot) {
    duct::editor::EditorChromeController controller;

    const auto provider = controller.BuildHitTestProvider(1280);

    EXPECT_EQ(provider.fallbackTitleBarHeight, 32);
    EXPECT_EQ(provider.fallbackResizeBorder, 6);
    EXPECT_TRUE(ContainsRegion(provider, duct::platform::WindowHitTestRegion::Caption));
    EXPECT_TRUE(ContainsRegion(provider, duct::platform::WindowHitTestRegion::MinimizeButton));
    EXPECT_TRUE(ContainsRegion(provider, duct::platform::WindowHitTestRegion::MaximizeButton));
    EXPECT_TRUE(ContainsRegion(provider, duct::platform::WindowHitTestRegion::CloseButton));
}

} // namespace
