#include "engine/ui/editor_surfaces/editor_workspace_empty_surface.h"
#include "engine/ui/editor_surfaces/editor_workspace_host_surface.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <array>

namespace {

using namespace duct::editor;
using duct::editor_widgets::DuctWorkspaceTabItemDesc;

TEST(EditorWorkspaceHostSurface, SeparatesTabStripFromActiveWorkspaceContent) {
    const std::array tabs{DuctWorkspaceTabItemDesc{.id = {.value = 1}, .label = "Scene"}};
    EditorWorkspaceHostSurfaceDesc desc{
        .id = {.value = "primary-workspace-host"},
        .rect = {.min = {.x = 0.0F, .y = 0.0F}, .max = {.x = 1280.0F, .y = 720.0F}},
        .tabStrip = {.tabs = tabs,
                     .activeTab = tabs.front().id,
                     .scale = duct::test::MakeUiLayoutScale()},
        .primaryHost = true,
    };
    auto layout = BuildEditorWorkspaceHostSurfaceLayout(desc);
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    EXPECT_FLOAT_EQ(layout.Unwrap().tabStripRect.Height(), 34.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().contentRect.min.y, 34.0F);
    EXPECT_FALSE(layout.Unwrap().empty);
}

TEST(EditorWorkspaceHostSurface, EmptyPrimaryHostKeepsFullBackdropBelowVisibleStrip) {
    EditorWorkspaceHostSurfaceDesc desc{
        .id = {.value = "primary-workspace-host"},
        .rect = {.min = {.x = 5.0F, .y = 7.0F}, .max = {.x = 1005.0F, .y = 707.0F}},
        .tabStrip = {.scale = duct::test::MakeUiLayoutScale()},
        .primaryHost = true,
    };
    auto layout = BuildEditorWorkspaceHostSurfaceLayout(desc);
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    EXPECT_TRUE(layout.Unwrap().empty);
    EXPECT_FLOAT_EQ(layout.Unwrap().contentRect.max.y, desc.rect.max.y);
}

TEST(EditorWorkspaceEmptySurface, ProvidesLargeDropTargetAndSeparateRestoreActions) {
    EditorWorkspaceEmptySurfaceDesc desc{
        .id = {.value = "empty"},
        .rect = {.min = {.x = 0.0F, .y = 34.0F}, .max = {.x = 1280.0F, .y = 720.0F}},
        .scale = duct::test::MakeUiLayoutScale(),
    };
    auto layout = BuildEditorWorkspaceEmptySurfaceLayout(desc);
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    EXPECT_GT(layout.Unwrap().dropTargetRect.Width(), 1000.0F);
    EXPECT_LT(layout.Unwrap().restoreSceneRect.max.x, layout.Unwrap().restoreAllRect.min.x);
    EXPECT_GT(layout.Unwrap().restoreSceneRect.Height(), 0.0F);
}

} // namespace
