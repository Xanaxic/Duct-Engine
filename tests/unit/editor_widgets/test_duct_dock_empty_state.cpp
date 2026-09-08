#include "engine/ui/editor_widgets/duct_dock_empty_state.h"

#include <gtest/gtest.h>

#include <string_view>

namespace {

using duct::dgui::Rect;
using duct::editor_widgets::BuildDockEmptyStateLayout;
using duct::editor_widgets::DockEmptyStateDesc;

[[nodiscard]] auto Contains(const Rect& outer, const Rect& inner) noexcept -> bool {
    return inner.min.x >= outer.min.x && inner.min.y >= outer.min.y && inner.max.x <= outer.max.x &&
           inner.max.y <= outer.max.y;
}

} // namespace

TEST(DuctDockEmptyStateLayout, RetainsTheFullPersistentCentralGeometry) {
    const Rect centralRect{
        .min = {.x = 100.0F, .y = 50.0F},
        .max = {.x = 900.0F, .y = 650.0F},
    };
    const auto layout = BuildDockEmptyStateLayout(DockEmptyStateDesc{
        .id = {.value = "test.empty-central"},
        .centralRect = centralRect,
    });

    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    EXPECT_EQ(layout.Unwrap().centralRect.min.x, centralRect.min.x);
    EXPECT_EQ(layout.Unwrap().centralRect.min.y, centralRect.min.y);
    EXPECT_EQ(layout.Unwrap().centralRect.max.x, centralRect.max.x);
    EXPECT_EQ(layout.Unwrap().centralRect.max.y, centralRect.max.y);
    EXPECT_TRUE(Contains(centralRect, layout.Unwrap().contentBounds));
    EXPECT_TRUE(Contains(centralRect, layout.Unwrap().actionRect));
    EXPECT_EQ(std::string_view{duct::editor_widgets::kDockEmptyStateTitle}, "No editor open");
    EXPECT_EQ(std::string_view{duct::editor_widgets::kDockEmptyStateDetail},
              "Drop a viewport or document here");
    EXPECT_EQ(std::string_view{duct::editor_widgets::kDockEmptyStateAction},
              "Open Scene Viewport");
}
