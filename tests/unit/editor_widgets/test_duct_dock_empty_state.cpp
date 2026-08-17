#include "engine/ui/editor_widgets/duct_dock_empty_state.h"

#include <gtest/gtest.h>

#include <string_view>

namespace {

using duct::dgui::DguiRect;
using duct::editor_widgets::BuildDuctDockEmptyStateLayout;
using duct::editor_widgets::DuctDockEmptyStateDesc;

[[nodiscard]] auto Contains(const DguiRect& outer, const DguiRect& inner) noexcept -> bool {
    return inner.min.x >= outer.min.x && inner.min.y >= outer.min.y && inner.max.x <= outer.max.x &&
           inner.max.y <= outer.max.y;
}

} // namespace

TEST(DuctDockEmptyStateLayout, RetainsTheFullPersistentCentralGeometry) {
    const DguiRect centralRect{
        .min = {.x = 100.0F, .y = 50.0F},
        .max = {.x = 900.0F, .y = 650.0F},
    };
    const auto layout = BuildDuctDockEmptyStateLayout(DuctDockEmptyStateDesc{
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
    EXPECT_EQ(std::string_view{duct::editor_widgets::kDuctDockEmptyStateTitle}, "No editor open");
    EXPECT_EQ(std::string_view{duct::editor_widgets::kDuctDockEmptyStateDetail},
              "Drop a viewport or document here");
    EXPECT_EQ(std::string_view{duct::editor_widgets::kDuctDockEmptyStateAction},
              "Open Scene Viewport");
}
