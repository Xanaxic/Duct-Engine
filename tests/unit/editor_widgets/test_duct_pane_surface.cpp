#include "engine/ui/editor_widgets/duct_dock_empty_state.h"
#include "engine/ui/editor_widgets/duct_pane_surface.h"

#include <gtest/gtest.h>

#include <string_view>

namespace {

using duct::dgui::DguiRect;
using duct::editor_widgets::BuildDuctDockEmptyStateLayout;
using duct::editor_widgets::BuildDuctPaneSurfaceLayout;
using duct::editor_widgets::BuildDuctSplitterLayout;
using duct::editor_widgets::DuctDockEmptyStateDesc;
using duct::editor_widgets::DuctPaneSurfaceDesc;
using duct::editor_widgets::DuctPaneSurfaceEdges;
using duct::editor_widgets::DuctSplitterDesc;
using duct::editor_widgets::DuctSplitterOrientation;

[[nodiscard]] auto Contains(const DguiRect& outer, const DguiRect& inner) noexcept -> bool {
    return inner.min.x >= outer.min.x && inner.min.y >= outer.min.y && inner.max.x <= outer.max.x &&
           inner.max.y <= outer.max.y;
}

} // namespace

TEST(DuctPaneSurfaceLayout, AppliesFourPixelOuterPadding) {
    const auto layout = BuildDuctPaneSurfaceLayout(DuctPaneSurfaceDesc{
        .allocationRect = {.min = {.x = 0.0F, .y = 0.0F}, .max = {.x = 400.0F, .y = 300.0F}},
    });

    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    EXPECT_FLOAT_EQ(layout.Unwrap().surfaceRect.min.x, 4.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().surfaceRect.min.y, 4.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().surfaceRect.max.x, 396.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().surfaceRect.max.y, 296.0F);
}

TEST(DuctPaneSurfaceLayout, SharedEdgesProduceOneFourPixelVisualGap) {
    const auto left = BuildDuctPaneSurfaceLayout(DuctPaneSurfaceDesc{
        .allocationRect = {.min = {.x = 0.0F, .y = 0.0F}, .max = {.x = 200.0F, .y = 300.0F}},
        .edges =
            DuctPaneSurfaceEdges{
                .leftOuter = true, .topOuter = true, .rightOuter = false, .bottomOuter = true},
    });
    const auto right = BuildDuctPaneSurfaceLayout(DuctPaneSurfaceDesc{
        .allocationRect = {.min = {.x = 200.0F, .y = 0.0F}, .max = {.x = 400.0F, .y = 300.0F}},
        .edges =
            DuctPaneSurfaceEdges{
                .leftOuter = false, .topOuter = true, .rightOuter = true, .bottomOuter = true},
    });

    ASSERT_TRUE(left.IsOk()) << left.GetError().Message();
    ASSERT_TRUE(right.IsOk()) << right.GetError().Message();
    EXPECT_FLOAT_EQ(left.Unwrap().surfaceRect.max.x, 198.0F);
    EXPECT_FLOAT_EQ(right.Unwrap().surfaceRect.min.x, 202.0F);
    EXPECT_FLOAT_EQ(right.Unwrap().surfaceRect.min.x - left.Unwrap().surfaceRect.max.x, 4.0F);
}

TEST(DuctPaneSurfaceLayout, SplitterHitAreaIsEightPixelsCenteredOnFourPixelGap) {
    const auto layout = BuildDuctSplitterLayout(DuctSplitterDesc{
        .orientation = DuctSplitterOrientation::Vertical,
        .center = 200.0F,
        .spanMin = 20.0F,
        .spanMax = 280.0F,
    });

    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    EXPECT_FLOAT_EQ(layout.Unwrap().visualGapRect.min.x, 198.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().visualGapRect.max.x, 202.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().hitRect.min.x, 196.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().hitRect.max.x, 204.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().visualGapRect.min.y, 20.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().hitRect.max.y, 280.0F);
}

TEST(DuctPaneSurfaceLayout, ShadowBoundsNeverEscapeTheVisibleSurface) {
    const auto layout = BuildDuctPaneSurfaceLayout(DuctPaneSurfaceDesc{
        .allocationRect = {.min = {.x = 10.0F, .y = 20.0F}, .max = {.x = 310.0F, .y = 220.0F}},
    });

    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    EXPECT_TRUE(Contains(layout.Unwrap().surfaceRect, layout.Unwrap().shadowBounds));
    EXPECT_TRUE(Contains(layout.Unwrap().surfaceRect, layout.Unwrap().contentRect));
}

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
