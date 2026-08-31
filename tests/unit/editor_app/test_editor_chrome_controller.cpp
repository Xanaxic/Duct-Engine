#include "editor-app/app/manager/project_manager_surface_route.h"

#include "engine/ui/editor_framework/editor_chrome_controller.h"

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
    const auto it = std::find_if(
        provider.regions.begin(), provider.regions.end(),
        [region](const duct::platform::WindowHitTestRect& rect) { return rect.region == region; });
    return it == provider.regions.end() ? nullptr : &*it;
}

[[nodiscard]] auto FindRegionRect(const duct::platform::WindowHitTestProvider& provider,
                                  duct::platform::WindowHitTestRegion region, std::int32_t x,
                                  std::int32_t y, std::int32_t width, std::int32_t height)
    -> const duct::platform::WindowHitTestRect* {
    const auto it = std::find_if(provider.regions.begin(), provider.regions.end(),
                                 [=](const duct::platform::WindowHitTestRect& rect) {
                                     return rect.region == region && rect.rect.x == x &&
                                            rect.rect.y == y && rect.rect.width == width &&
                                            rect.rect.height == height;
                                 });
    return it == provider.regions.end() ? nullptr : &*it;
}

TEST(EditorChromeController, BuildsCustomChromeHitTestSnapshot) {
    duct::editor::EditorChromeController controller;
    duct::editor_widgets::DuctWindowChromeButtonStripResult strip{
        .titleBarRect =
            duct::editor_widgets::DuctWindowChromeRect{
                .x = 0.0F, .y = 0.0F, .width = 1280.0F, .height = 32.0F},
        .buttonStripRect =
            duct::editor_widgets::DuctWindowChromeRect{
                .x = 1142.0F, .y = 0.0F, .width = 138.0F, .height = 32.0F},
        .minimizeButtonRect =
            duct::editor_widgets::DuctWindowChromeRect{
                .x = 1142.0F, .y = 0.0F, .width = 46.0F, .height = 32.0F},
        .maximizeButtonRect =
            duct::editor_widgets::DuctWindowChromeRect{
                .x = 1188.0F, .y = 0.0F, .width = 46.0F, .height = 32.0F},
        .closeButtonRect =
            duct::editor_widgets::DuctWindowChromeRect{
                .x = 1234.0F, .y = 0.0F, .width = 46.0F, .height = 32.0F},
    };

    const auto result = controller.BuildHitTestProvider(1280, strip);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& provider = result.Unwrap();
    EXPECT_EQ(provider.fallbackTitleBarHeight, 32);
    EXPECT_EQ(provider.fallbackResizeBorder, 6);
    EXPECT_TRUE(ContainsRegion(provider, duct::platform::WindowHitTestRegion::Caption));
    EXPECT_FALSE(ContainsRegion(provider, duct::platform::WindowHitTestRegion::MinimizeButton));
    EXPECT_TRUE(ContainsRegion(provider, duct::platform::WindowHitTestRegion::MaximizeButton));
    EXPECT_FALSE(ContainsRegion(provider, duct::platform::WindowHitTestRegion::CloseButton));
    const auto* maximize = FindRegionRect(
        provider, duct::platform::WindowHitTestRegion::MaximizeButton, 1188, 6, 46, 26);
    ASSERT_NE(maximize, nullptr);
    const auto* close =
        FindRegionRect(provider, duct::platform::WindowHitTestRegion::Client, 1234, 6, 46, 26);
    ASSERT_NE(close, nullptr);
    EXPECT_EQ(close->rect.x, 1234);
    EXPECT_EQ(close->rect.y, 6);
    EXPECT_EQ(close->rect.width, 46);
    EXPECT_EQ(close->rect.height, 26);
}

TEST(ProjectManagerChrome, KeepsNativeMaximizeHitTestWithClientDrawnPresentation) {
    duct::platform::WindowHitTestProvider provider;
    provider.regions.push_back(duct::platform::WindowHitTestRect{
        .region = duct::platform::WindowHitTestRegion::MaximizeButton,
        .rect = duct::platform::WindowChromeRect{.x = 10, .y = 6, .width = 46, .height = 58},
    });
    provider.regions.push_back(duct::platform::WindowHitTestRect{
        .region = duct::platform::WindowHitTestRegion::Caption,
        .rect = duct::platform::WindowChromeRect{.x = 0, .y = 6, .width = 10, .height = 58},
    });

    duct::editor::detail::ConfigureProjectManagerMaximizeButtonPresentation(provider);

    ASSERT_EQ(provider.regions.size(), 2U);
    EXPECT_EQ(provider.maximizeButtonPaintPolicy,
              duct::platform::WindowMaximizeButtonPaintPolicy::ClientDrawn);
    EXPECT_EQ(provider.regions[0].region, duct::platform::WindowHitTestRegion::MaximizeButton);
    EXPECT_EQ(provider.regions[1].region, duct::platform::WindowHitTestRegion::Caption);
}

TEST(ProjectManagerChrome, ExecutesMaximizeOnlyWhenClientOwnsTheAction) {
    duct::platform::WindowChromeCapabilities capabilities;
    capabilities.maximizeButtonActionOwner =
        duct::platform::WindowMaximizeButtonActionOwner::Client;
    EXPECT_TRUE(duct::editor::detail::ShouldExecuteProjectManagerMaximizeAction(capabilities));

    capabilities.maximizeButtonActionOwner =
        duct::platform::WindowMaximizeButtonActionOwner::Platform;
    EXPECT_FALSE(duct::editor::detail::ShouldExecuteProjectManagerMaximizeAction(capabilities));
}

TEST(EditorChromeController, BuildsCustomChromeHitTestSnapshotFromLayoutTokens) {
    duct::editor::EditorChromeController controller;
    ASSERT_TRUE(controller
                    .SetLayoutTokens(duct::editor::EditorChromeLayoutTokens{
                        .titleBarHeight = 40,
                        .resizeBorder = 8,
                        .buttonWidth = 50,
                        .dragWidth = 180,
                    })
                    .IsOk());
    duct::editor_widgets::DuctWindowChromeButtonStripResult strip{
        .titleBarRect =
            duct::editor_widgets::DuctWindowChromeRect{
                .x = 0.0F, .y = 0.0F, .width = 1024.0F, .height = 40.0F},
        .buttonStripRect =
            duct::editor_widgets::DuctWindowChromeRect{
                .x = 874.0F, .y = 0.0F, .width = 150.0F, .height = 40.0F},
        .minimizeButtonRect =
            duct::editor_widgets::DuctWindowChromeRect{
                .x = 874.0F, .y = 0.0F, .width = 50.0F, .height = 40.0F},
        .maximizeButtonRect =
            duct::editor_widgets::DuctWindowChromeRect{
                .x = 924.0F, .y = 0.0F, .width = 50.0F, .height = 40.0F},
        .closeButtonRect =
            duct::editor_widgets::DuctWindowChromeRect{
                .x = 974.0F, .y = 0.0F, .width = 50.0F, .height = 40.0F},
    };

    const auto result = controller.BuildHitTestProvider(1024, strip);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& provider = result.Unwrap();
    EXPECT_EQ(provider.fallbackTitleBarHeight, 40);
    EXPECT_EQ(provider.fallbackResizeBorder, 8);
    const auto* caption = FindRegion(provider, duct::platform::WindowHitTestRegion::Caption);
    ASSERT_NE(caption, nullptr);
    EXPECT_EQ(caption->rect.x, 0);
    EXPECT_EQ(caption->rect.y, 8);
    EXPECT_EQ(caption->rect.width, 180);
    EXPECT_EQ(caption->rect.height, 32);
    const auto* close =
        FindRegionRect(provider, duct::platform::WindowHitTestRegion::Client, 974, 8, 50, 32);
    ASSERT_NE(close, nullptr);
    EXPECT_EQ(close->rect.x, 974);
    EXPECT_EQ(close->rect.y, 8);
    EXPECT_EQ(close->rect.width, 50);
    EXPECT_EQ(close->rect.height, 32);
}

TEST(EditorChromeController, ClampsCaptionHitTestToButtonStrip) {
    duct::editor::EditorChromeController controller;
    ASSERT_TRUE(controller
                    .SetLayoutTokens(duct::editor::EditorChromeLayoutTokens{
                        .titleBarHeight = 32,
                        .resizeBorder = 6,
                        .buttonWidth = 46,
                        .dragWidth = 2000,
                    })
                    .IsOk());
    duct::editor_widgets::DuctWindowChromeButtonStripResult strip{
        .titleBarRect =
            duct::editor_widgets::DuctWindowChromeRect{
                .x = 0.0F, .y = 0.0F, .width = 1280.0F, .height = 32.0F},
        .buttonStripRect =
            duct::editor_widgets::DuctWindowChromeRect{
                .x = 1142.0F, .y = 0.0F, .width = 138.0F, .height = 32.0F},
        .minimizeButtonRect =
            duct::editor_widgets::DuctWindowChromeRect{
                .x = 1142.0F, .y = 0.0F, .width = 46.0F, .height = 32.0F},
        .maximizeButtonRect =
            duct::editor_widgets::DuctWindowChromeRect{
                .x = 1188.0F, .y = 0.0F, .width = 46.0F, .height = 32.0F},
        .closeButtonRect =
            duct::editor_widgets::DuctWindowChromeRect{
                .x = 1234.0F, .y = 0.0F, .width = 46.0F, .height = 32.0F},
    };

    const auto result = controller.BuildHitTestProvider(1280, strip);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& provider = result.Unwrap();
    const auto* caption = FindRegion(provider, duct::platform::WindowHitTestRegion::Caption);
    ASSERT_NE(caption, nullptr);
    EXPECT_EQ(caption->rect.x, 0);
    EXPECT_EQ(caption->rect.y, 6);
    EXPECT_EQ(caption->rect.width, 1142);
    EXPECT_EQ(caption->rect.height, 26);
    const auto* client =
        FindRegionRect(provider, duct::platform::WindowHitTestRegion::Client, 1142, 6, 46, 26);
    EXPECT_NE(client, nullptr);
}

TEST(EditorChromeController, RejectsInvalidLayoutTokens) {
    duct::editor::EditorChromeController controller;

    auto result = controller.SetLayoutTokens(duct::editor::EditorChromeLayoutTokens{
        .titleBarHeight = 0,
        .resizeBorder = 8,
        .buttonWidth = 50,
        .dragWidth = 180,
    });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorChromeController, KeepsIndependentChromeStateForEveryManagedWindow) {
    duct::editor::EditorChromeController controller;
    const duct::platform::WindowId primary{.index = 1, .generation = 4};
    const duct::platform::WindowId auxiliary{.index = 2, .generation = 4};

    duct::platform::WindowChromeCapabilities primaryCapabilities;
    primaryCapabilities.nativeDecorated = true;
    duct::platform::WindowChromeCapabilities auxiliaryCapabilities;
    auxiliaryCapabilities.nativeDecorated = false;
    auxiliaryCapabilities.customEditorChrome = true;

    ASSERT_TRUE(controller
                    .RegisterManagedWindow({
                        .windowId = primary,
                        .mode = duct::platform::WindowChromeMode::NativeDecorated,
                        .capabilities = primaryCapabilities,
                    })
                    .IsOk());
    ASSERT_TRUE(controller
                    .RegisterManagedWindow({
                        .windowId = auxiliary,
                        .mode = duct::platform::WindowChromeMode::CustomEditorChrome,
                        .capabilities = auxiliaryCapabilities,
                    })
                    .IsOk());

    auto primaryState = controller.ManagedWindowState(primary);
    auto auxiliaryState = controller.ManagedWindowState(auxiliary);
    ASSERT_TRUE(primaryState.IsOk()) << primaryState.GetError().Message();
    ASSERT_TRUE(auxiliaryState.IsOk()) << auxiliaryState.GetError().Message();
    EXPECT_EQ(primaryState.Unwrap().mode, duct::platform::WindowChromeMode::NativeDecorated);
    EXPECT_EQ(auxiliaryState.Unwrap().mode, duct::platform::WindowChromeMode::CustomEditorChrome);
    EXPECT_FALSE(primaryState.Unwrap().capabilities.customEditorChrome);
    EXPECT_TRUE(auxiliaryState.Unwrap().capabilities.customEditorChrome);

    ASSERT_TRUE(controller.UnregisterManagedWindow(auxiliary).IsOk());
    EXPECT_TRUE(controller.ManagedWindowState(primary).IsOk());
    EXPECT_TRUE(controller.ManagedWindowState(auxiliary).IsErr());
}

TEST(EditorChromeController, RejectsInvalidHitTestStripSnapshot) {
    duct::editor::EditorChromeController controller;
    duct::editor_widgets::DuctWindowChromeButtonStripResult strip{
        .titleBarRect =
            duct::editor_widgets::DuctWindowChromeRect{
                .x = 0.0F, .y = 0.0F, .width = 1280.0F, .height = 32.0F},
        .buttonStripRect =
            duct::editor_widgets::DuctWindowChromeRect{
                .x = 1240.0F, .y = 0.0F, .width = -40.0F, .height = 32.0F},
        .minimizeButtonRect =
            duct::editor_widgets::DuctWindowChromeRect{
                .x = 1240.0F, .y = 0.0F, .width = 0.0F, .height = 32.0F},
        .maximizeButtonRect =
            duct::editor_widgets::DuctWindowChromeRect{
                .x = 1240.0F, .y = 0.0F, .width = 20.0F, .height = 32.0F},
        .closeButtonRect =
            duct::editor_widgets::DuctWindowChromeRect{
                .x = 1260.0F, .y = 0.0F, .width = 20.0F, .height = 32.0F},
    };

    const auto result = controller.BuildHitTestProvider(1280, strip);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorChromeController, RejectsTooNarrowHitTestWindow) {
    duct::editor::EditorChromeController controller;
    duct::editor_widgets::DuctWindowChromeButtonStripResult strip{
        .titleBarRect =
            duct::editor_widgets::DuctWindowChromeRect{
                .x = 0.0F, .y = 0.0F, .width = 2.0F, .height = 32.0F},
        .buttonStripRect =
            duct::editor_widgets::DuctWindowChromeRect{
                .x = 0.0F, .y = 0.0F, .width = 2.0F, .height = 32.0F},
        .minimizeButtonRect =
            duct::editor_widgets::DuctWindowChromeRect{
                .x = 0.0F, .y = 0.0F, .width = 0.66F, .height = 32.0F},
        .maximizeButtonRect =
            duct::editor_widgets::DuctWindowChromeRect{
                .x = 0.66F, .y = 0.0F, .width = 0.67F, .height = 32.0F},
        .closeButtonRect =
            duct::editor_widgets::DuctWindowChromeRect{
                .x = 1.33F, .y = 0.0F, .width = 0.67F, .height = 32.0F},
    };

    const auto result = controller.BuildHitTestProvider(2, strip);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorChromeController, WindowChromeButtonStripRejectsInvalidWidth) {
    auto result = duct::editor_widgets::DuctWindowChromeButtonStrip(
        duct::editor_widgets::DuctWindowChromeButtonStripDesc{
            .logicalWidth = 0,
        });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorChromeController, BuildsManagedHitTestForCriticalChromeWidth) {
    duct::editor::EditorChromeController controller;
    auto layout = duct::editor_widgets::BuildDuctToolWindowChromeLayout({
        .logicalWidth = 100,
        .titleBarHeight = duct::editor_widgets::kDuctToolWindowChromeHeight,
        .buttonWidth = duct::editor_widgets::kDuctToolWindowControlWidth,
    });
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();

    auto provider = controller.BuildHitTestProvider(100, 200, layout.Unwrap());

    ASSERT_TRUE(provider.IsOk()) << provider.GetError().Message();
    EXPECT_NE(FindRegionRect(provider.Unwrap(), duct::platform::WindowHitTestRegion::MaximizeButton,
                             28, 6, 36, 22),
              nullptr);
    EXPECT_NE(FindRegionRect(provider.Unwrap(), duct::platform::WindowHitTestRegion::Client, 64, 6,
                             36, 22),
              nullptr);
}

} // namespace
