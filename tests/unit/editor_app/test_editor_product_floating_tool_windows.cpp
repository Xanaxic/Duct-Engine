#include "editor-app/app/product/editor_product_floating_tool_windows.h"

#include "engine/platform/window_chrome.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"

#include <gtest/gtest.h>

#include <array>

namespace duct::editor {
namespace {

TEST(EditorProductFloatingToolWindows, ReconcileAddsNewRootWithoutAPlatformWindow) {
    FloatingToolWindows windows;
    ChromeController chrome;
    const workspace::FloatingWindowId window{1};
    const std::array acceptedRoots{workspace::FloatingRoot{.windowId = window}};

    const auto reconciled = windows.Reconcile(acceptedRoots, chrome);
    ASSERT_TRUE(reconciled.IsOk()) << reconciled.GetError().Message();

    const auto* runtime = windows.Find(window);
    ASSERT_NE(runtime, nullptr);
    EXPECT_EQ(runtime->window, window);
    EXPECT_FALSE(runtime->viewport.IsValid());
    EXPECT_FALSE(runtime->platformWindow.has_value());
    EXPECT_FALSE(runtime->contentRect.has_value());
}

TEST(EditorProductFloatingToolWindows, ReconcileUnregistersChromeWhenRootDisappears) {
    FloatingToolWindows windows;
    ChromeController chrome;
    const workspace::FloatingWindowId window{1};
    const platform::WindowId native{.index = 2, .generation = 4};
    const std::array acceptedRoots{workspace::FloatingRoot{.windowId = window}};

    platform::WindowChromeCapabilities capabilities;
    capabilities.customEditorChrome = true;
    ASSERT_TRUE(chrome
                    .RegisterManagedWindow({
                        .windowId = native,
                        .mode = platform::WindowChromeMode::CustomEditorChrome,
                        .capabilities = capabilities,
                    })
                    .IsOk());
    ASSERT_TRUE(windows.Reconcile(acceptedRoots, chrome).IsOk());
    auto* runtime = windows.Find(window);
    ASSERT_NE(runtime, nullptr);
    runtime->platformWindow = native;

    const auto reconciled = windows.Reconcile({}, chrome);
    ASSERT_TRUE(reconciled.IsOk()) << reconciled.GetError().Message();
    EXPECT_EQ(windows.Find(window), nullptr);
    EXPECT_TRUE(chrome.ManagedWindowState(native).IsErr());
}

TEST(EditorProductFloatingToolWindows, CommittedGrowthSurvivesOldFramePlacementWriteback) {
    FloatingToolWindows windows;
    ChromeController chrome;
    const workspace::FloatingWindowId window{1};
    const workspace::LogicalRect original{.x = 100, .y = 100, .width = 340, .height = 446};
    const workspace::LogicalRect grown{.x = 100, .y = 100, .width = 404, .height = 446};
    const std::array before{workspace::FloatingRoot{.windowId = window, .logicalRect = original}};
    const std::array after{workspace::FloatingRoot{.windowId = window, .logicalRect = grown}};
    ASSERT_TRUE(windows.Reconcile(before, chrome).IsOk());
    windows.Find(window)->contentRect = original;
    windows.RequestPlacements(before, after);
    ASSERT_EQ(windows.Find(window)->placementRequest, grown);
    EXPECT_FALSE(windows.Find(window)->placementSubmitted);
    const std::array oldFrame{
        workspace::FloatingWindowPlacement{.window = window, .logicalRect = original}};
    EXPECT_TRUE(windows.FilterLivePlacements(after, oldFrame).empty());
    workspace::AcceptedState presentation;
    presentation.layout.floatingRoots.assign(after.begin(), after.end());
    windows.ApplyRuntimeGeometry(presentation);
    EXPECT_EQ(presentation.layout.floatingRoots.front().logicalRect, grown);
    ASSERT_TRUE(windows.Reconcile({}, chrome).IsOk());
    EXPECT_EQ(windows.Find(window), nullptr);
}

TEST(EditorProductFloatingToolWindows, FilterLivePlacementsOmitsClosedWindows) {
    const workspace::FloatingWindowId live{1};
    const workspace::FloatingWindowId closed{2};
    const workspace::LogicalRect liveRect{.x = 8.0F, .y = 16.0F, .width = 320.0F, .height = 240.0F};
    const std::array acceptedRoots{workspace::FloatingRoot{.windowId = live}};
    const std::array pending{
        workspace::FloatingWindowPlacement{.window = live, .logicalRect = liveRect},
        workspace::FloatingWindowPlacement{
            .window = closed,
            .logicalRect = {.x = 40.0F, .y = 50.0F, .width = 100.0F, .height = 80.0F},
        },
    };

    const auto livePlacements = FloatingToolWindows{}.FilterLivePlacements(acceptedRoots, pending);
    ASSERT_EQ(livePlacements.size(), 1U);
    EXPECT_EQ(livePlacements.front().window, live);
    EXPECT_EQ(livePlacements.front().logicalRect, liveRect);
}

} // namespace
} // namespace duct::editor
