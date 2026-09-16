#include "engine/ui/dgui/dgui_layout.h"

#include <gtest/gtest.h>

#include <limits>
#include <utility>

TEST(DguiLayout, Split3ComputesSnappedColumns) {
    const duct::dgui::Split3Desc desc{
        .rect =
            duct::dgui::Rect{
                .min = duct::dgui::Vec2{.x = 0.2F, .y = 1.4F},
                .max = duct::dgui::Vec2{.x = 300.2F, .y = 51.4F},
            },
        .leftWidth = 80.0F,
        .rightWidth = 60.0F,
        .gap = 10.0F,
    };

    auto split = duct::dgui::Split3(desc);

    ASSERT_TRUE(split.IsOk()) << split.GetError().Message();
    EXPECT_FLOAT_EQ(split.Unwrap().left.min.x, 0.0F);
    EXPECT_FLOAT_EQ(split.Unwrap().left.max.x, 80.0F);
    EXPECT_FLOAT_EQ(split.Unwrap().center.min.x, 90.0F);
    EXPECT_FLOAT_EQ(split.Unwrap().center.max.x, 230.0F);
    EXPECT_FLOAT_EQ(split.Unwrap().right.min.x, 240.0F);
    EXPECT_FLOAT_EQ(split.Unwrap().right.max.x, 300.0F);
}

TEST(DguiLayout, Split3RejectsInvalidDimensions) {
    const duct::dgui::Rect rect{
        .min = duct::dgui::Vec2{.x = 0.0F, .y = 0.0F},
        .max = duct::dgui::Vec2{.x = 100.0F, .y = 20.0F},
    };

    EXPECT_TRUE(duct::dgui::Split3(duct::dgui::Split3Desc{
                                       .rect = rect,
                                       .leftWidth = 20.0F,
                                       .rightWidth = 20.0F,
                                       .gap = -1.0F,
                                   })
                    .IsErr());
    EXPECT_TRUE(duct::dgui::Split3(duct::dgui::Split3Desc{
                                       .rect = rect,
                                       .leftWidth = 80.0F,
                                       .rightWidth = 20.0F,
                                       .gap = 1.0F,
                                   })
                    .IsErr());
}

TEST(DguiLayout, RowColumnsComputesProductRowRects) {
    const duct::dgui::RowColumnsDesc desc{
        .rect =
            duct::dgui::Rect{
                .min = duct::dgui::Vec2{.x = 3.3F, .y = 7.6F},
                .max = duct::dgui::Vec2{.x = 503.3F, .y = 27.6F},
            },
        .iconWidth = 56.0F,
        .versionWidth = 110.0F,
        .statusWidth = 150.0F,
        .chevronWidth = 24.0F,
        .gap = 12.0F,
    };

    auto columns = duct::dgui::RowColumns(desc);

    ASSERT_TRUE(columns.IsOk()) << columns.GetError().Message();
    EXPECT_FLOAT_EQ(columns.Unwrap().icon.min.x, 3.0F);
    EXPECT_FLOAT_EQ(columns.Unwrap().icon.max.x, 59.0F);
    EXPECT_FLOAT_EQ(columns.Unwrap().main.min.x, 71.0F);
    EXPECT_FLOAT_EQ(columns.Unwrap().main.max.x, 183.0F);
    EXPECT_FLOAT_EQ(columns.Unwrap().version.min.x, 195.0F);
    EXPECT_FLOAT_EQ(columns.Unwrap().version.max.x, 305.0F);
    EXPECT_FLOAT_EQ(columns.Unwrap().status.min.x, 317.0F);
    EXPECT_FLOAT_EQ(columns.Unwrap().status.max.x, 467.0F);
    EXPECT_FLOAT_EQ(columns.Unwrap().chevron.min.x, 479.0F);
    EXPECT_FLOAT_EQ(columns.Unwrap().chevron.max.x, 503.0F);
}

TEST(DguiLayout, RowColumnsRejectsInvalidDimensions) {
    const duct::dgui::Rect rect{
        .min = duct::dgui::Vec2{.x = 0.0F, .y = 0.0F},
        .max = duct::dgui::Vec2{.x = 80.0F, .y = 20.0F},
    };

    EXPECT_TRUE(duct::dgui::RowColumns(duct::dgui::RowColumnsDesc{
                                           .rect = rect,
                                           .iconWidth = -1.0F,
                                           .versionWidth = 10.0F,
                                           .statusWidth = 10.0F,
                                           .chevronWidth = 10.0F,
                                           .gap = 4.0F,
                                       })
                    .IsErr());
    EXPECT_TRUE(duct::dgui::RowColumns(duct::dgui::RowColumnsDesc{
                                           .rect = rect,
                                           .iconWidth = 24.0F,
                                           .versionWidth = 24.0F,
                                           .statusWidth = 24.0F,
                                           .chevronWidth = 24.0F,
                                           .gap = 4.0F,
                                       })
                    .IsErr());
}

TEST(DguiLayout, PixelSnappingRoundsToNearestPixel) {
    EXPECT_FLOAT_EQ(duct::dgui::SnapToPixel(1.2F), 1.0F);
    EXPECT_FLOAT_EQ(duct::dgui::SnapToPixel(1.6F), 2.0F);

    const auto rect = duct::dgui::SnapRectToPixelGrid(duct::dgui::Rect{
        .min = duct::dgui::Vec2{.x = 0.49F, .y = 1.51F},
        .max = duct::dgui::Vec2{.x = 10.50F, .y = 20.49F},
    });
    EXPECT_FLOAT_EQ(rect.min.x, 0.0F);
    EXPECT_FLOAT_EQ(rect.min.y, 2.0F);
    EXPECT_FLOAT_EQ(rect.max.x, 11.0F);
    EXPECT_FLOAT_EQ(rect.max.y, 20.0F);
}

TEST(DguiLayout, FramebufferPixelSnappingPreservesFractionalLogicalCoordinates) {
    EXPECT_FLOAT_EQ(duct::dgui::SnapToFramebufferPixel(10.1F, 1.25F), 10.4F);
    EXPECT_FLOAT_EQ(duct::dgui::SnapToFramebufferPixel(10.6F, 1.25F), 10.4F);
    EXPECT_NEAR(duct::dgui::SnapToFramebufferPixel(10.4F, 1.5F), 10.666666F, 0.00001F);
    EXPECT_FLOAT_EQ(duct::dgui::SnapToFramebufferPixel(10.4F, 2.0F), 10.5F);

    const auto position = duct::dgui::SnapToFramebufferPixelGrid({.x = 4.2F, .y = 7.7F}, 1.25F);
    EXPECT_FLOAT_EQ(position.x, 4.0F);
    EXPECT_FLOAT_EQ(position.y, 8.0F);

    EXPECT_FLOAT_EQ(duct::dgui::SnapToFramebufferPixel(3.25F, 0.0F), 3.25F);
}

TEST(DguiLayout, IsFiniteRectAcceptsEmptyAndInvertedCoordinates) {
    const duct::dgui::Rect empty{
        .min = duct::dgui::Vec2{.x = 4.0F, .y = 8.0F},
        .max = duct::dgui::Vec2{.x = 4.0F, .y = 8.0F},
    };
    const duct::dgui::Rect inverted{
        .min = duct::dgui::Vec2{.x = 10.0F, .y = 10.0F},
        .max = duct::dgui::Vec2{.x = 2.0F, .y = 3.0F},
    };
    EXPECT_TRUE(duct::dgui::IsFiniteRect(empty));
    EXPECT_TRUE(duct::dgui::IsFiniteRect(inverted));
    EXPECT_FALSE(duct::dgui::IsFiniteNonEmptyRect(empty));
    EXPECT_FALSE(duct::dgui::IsFiniteNonEmptyRect(inverted));
}

TEST(DguiLayout, IsFiniteRectRejectsNonFiniteCorners) {
    const duct::dgui::Rect nanRect{
        .min = duct::dgui::Vec2{.x = std::numeric_limits<float>::quiet_NaN(), .y = 0.0F},
        .max = duct::dgui::Vec2{.x = 1.0F, .y = 1.0F},
    };
    const duct::dgui::Rect infRect{
        .min = duct::dgui::Vec2{.x = 0.0F, .y = 0.0F},
        .max = duct::dgui::Vec2{.x = std::numeric_limits<float>::infinity(), .y = 1.0F},
    };
    EXPECT_FALSE(duct::dgui::IsFiniteRect(nanRect));
    EXPECT_FALSE(duct::dgui::IsFiniteRect(infRect));
    EXPECT_FALSE(duct::dgui::IsFiniteNonEmptyRect(nanRect));
    EXPECT_FALSE(duct::dgui::IsFiniteNonEmptyRect(infRect));
}

TEST(DguiLayout, IsFiniteNonEmptyRectRequiresPositiveArea) {
    const duct::dgui::Rect area{
        .min = duct::dgui::Vec2{.x = 1.0F, .y = 2.0F},
        .max = duct::dgui::Vec2{.x = 5.0F, .y = 6.0F},
    };
    EXPECT_TRUE(duct::dgui::IsFiniteNonEmptyRect(area));
}

TEST(DguiLayout, InsetRectOffsetsEachEdge) {
    const duct::dgui::Rect rect{
        .min = duct::dgui::Vec2{.x = 10.0F, .y = 20.0F},
        .max = duct::dgui::Vec2{.x = 40.0F, .y = 50.0F},
    };
    const auto inset = duct::dgui::InsetRect(rect, 2.0F, 3.0F, 4.0F, 5.0F);
    EXPECT_FLOAT_EQ(inset.min.x, 12.0F);
    EXPECT_FLOAT_EQ(inset.min.y, 23.0F);
    EXPECT_FLOAT_EQ(inset.max.x, 36.0F);
    EXPECT_FLOAT_EQ(inset.max.y, 45.0F);

    const auto symmetric = duct::dgui::InsetRect(rect, 1.0F, 2.0F);
    EXPECT_FLOAT_EQ(symmetric.min.x, 11.0F);
    EXPECT_FLOAT_EQ(symmetric.min.y, 22.0F);
    EXPECT_FLOAT_EQ(symmetric.max.x, 39.0F);
    EXPECT_FLOAT_EQ(symmetric.max.y, 48.0F);
}

TEST(DguiLayout, CenterInRectPlacesSizeInOuter) {
    const duct::dgui::Rect outer{
        .min = duct::dgui::Vec2{.x = 0.0F, .y = 10.0F},
        .max = duct::dgui::Vec2{.x = 20.0F, .y = 30.0F},
    };
    const auto centered = duct::dgui::CenterInRect(outer, {.x = 8.0F, .y = 4.0F});
    EXPECT_FLOAT_EQ(centered.min.x, 6.0F);
    EXPECT_FLOAT_EQ(centered.min.y, 18.0F);
    EXPECT_FLOAT_EQ(centered.max.x, 14.0F);
    EXPECT_FLOAT_EQ(centered.max.y, 22.0F);
}

TEST(DguiLayout, AlignInRectHonorsStartAndEnd) {
    const duct::dgui::Rect outer{
        .min = duct::dgui::Vec2{.x = 2.0F, .y = 4.0F},
        .max = duct::dgui::Vec2{.x = 12.0F, .y = 14.0F},
    };
    const auto aligned = duct::dgui::AlignInRect(outer, {.x = 3.0F, .y = 5.0F},
                                                 duct::dgui::Align::End, duct::dgui::Align::Start);
    EXPECT_FLOAT_EQ(aligned.min.x, 9.0F);
    EXPECT_FLOAT_EQ(aligned.min.y, 4.0F);
    EXPECT_FLOAT_EQ(aligned.max.x, 12.0F);
    EXPECT_FLOAT_EQ(aligned.max.y, 9.0F);
}

TEST(DguiLayout, ColumnTakesSequentialTopSlicesAndLeavesRemainder) {
    const duct::dgui::Rect rect{
        .min = duct::dgui::Vec2{.x = 3.25F, .y = 7.5F},
        .max = duct::dgui::Vec2{.x = 100.75F, .y = 80.0F},
    };
    auto columnResult = duct::dgui::Column(rect);
    ASSERT_TRUE(columnResult.IsOk()) << columnResult.GetError().Message();
    auto column = std::move(columnResult).Unwrap();

    auto firstResult = column.Take(10.25F);
    ASSERT_TRUE(firstResult.IsOk()) << firstResult.GetError().Message();
    const auto first = std::move(firstResult).Unwrap();
    EXPECT_FLOAT_EQ(first.min.x, 3.25F);
    EXPECT_FLOAT_EQ(first.min.y, 7.5F);
    EXPECT_FLOAT_EQ(first.max.x, 100.75F);
    EXPECT_FLOAT_EQ(first.max.y, 17.75F);

    auto secondResult = column.Take(20.5F);
    ASSERT_TRUE(secondResult.IsOk()) << secondResult.GetError().Message();
    const auto second = std::move(secondResult).Unwrap();
    EXPECT_FLOAT_EQ(second.min.y, 17.75F);
    EXPECT_FLOAT_EQ(second.max.y, 38.25F);

    const auto remaining = column.Remaining();
    EXPECT_FLOAT_EQ(remaining.min.x, 3.25F);
    EXPECT_FLOAT_EQ(remaining.min.y, 38.25F);
    EXPECT_FLOAT_EQ(remaining.max.x, 100.75F);
    EXPECT_FLOAT_EQ(remaining.max.y, 80.0F);
}

TEST(DguiLayout, ColumnAllowsZeroHeightSlices) {
    auto zeroHeightResult = duct::dgui::Column(duct::dgui::Rect{
        .min = duct::dgui::Vec2{.x = 4.0F, .y = 8.0F},
        .max = duct::dgui::Vec2{.x = 20.0F, .y = 18.0F},
    });
    ASSERT_TRUE(zeroHeightResult.IsOk()) << zeroHeightResult.GetError().Message();
    auto zeroHeight = std::move(zeroHeightResult).Unwrap();
    auto zeroSliceResult = zeroHeight.Take(0.0F);
    ASSERT_TRUE(zeroSliceResult.IsOk()) << zeroSliceResult.GetError().Message();
    const auto zeroSlice = std::move(zeroSliceResult).Unwrap();
    EXPECT_FLOAT_EQ(zeroSlice.min.y, 8.0F);
    EXPECT_FLOAT_EQ(zeroSlice.max.y, 8.0F);
    EXPECT_FLOAT_EQ(zeroHeight.Remaining().min.y, 8.0F);
    EXPECT_FLOAT_EQ(zeroHeight.Remaining().max.y, 18.0F);
}

TEST(DguiLayout, ColumnAcceptsEmptyRects) {
    auto emptyResult = duct::dgui::Column(duct::dgui::Rect{
        .min = duct::dgui::Vec2{.x = 4.0F, .y = 8.0F},
        .max = duct::dgui::Vec2{.x = 4.0F, .y = 8.0F},
    });
    ASSERT_TRUE(emptyResult.IsOk()) << emptyResult.GetError().Message();
    auto empty = std::move(emptyResult).Unwrap();
    auto emptySliceResult = empty.Take(0.0F);
    ASSERT_TRUE(emptySliceResult.IsOk()) << emptySliceResult.GetError().Message();
    EXPECT_FLOAT_EQ(empty.Remaining().min.x, 4.0F);
    EXPECT_FLOAT_EQ(empty.Remaining().max.x, 4.0F);
}

TEST(DguiLayout, ColumnRejectsNonFiniteOrInvertedInitialRects) {
    const auto nonFinite = duct::dgui::Column(duct::dgui::Rect{
        .min = duct::dgui::Vec2{.x = std::numeric_limits<float>::quiet_NaN(), .y = 0.0F},
        .max = duct::dgui::Vec2{.x = 10.0F, .y = 10.0F},
    });
    EXPECT_TRUE(nonFinite.IsErr());

    const auto inverted = duct::dgui::Column(duct::dgui::Rect{
        .min = duct::dgui::Vec2{.x = 10.0F, .y = 10.0F},
        .max = duct::dgui::Vec2{.x = 2.0F, .y = 3.0F},
    });
    EXPECT_TRUE(inverted.IsErr());
}

TEST(DguiLayout, ColumnRejectsInvalidTakeWithoutAdvancing) {
    auto columnResult = duct::dgui::Column(duct::dgui::Rect{
        .min = duct::dgui::Vec2{.x = 2.0F, .y = 5.0F},
        .max = duct::dgui::Vec2{.x = 30.0F, .y = 15.0F},
    });
    ASSERT_TRUE(columnResult.IsOk()) << columnResult.GetError().Message();
    auto column = std::move(columnResult).Unwrap();

    const auto unchanged = [&column]() {
        const auto remaining = column.Remaining();
        EXPECT_FLOAT_EQ(remaining.min.x, 2.0F);
        EXPECT_FLOAT_EQ(remaining.min.y, 5.0F);
        EXPECT_FLOAT_EQ(remaining.max.x, 30.0F);
        EXPECT_FLOAT_EQ(remaining.max.y, 15.0F);
    };

    auto nonFinite = column.Take(std::numeric_limits<float>::quiet_NaN());
    EXPECT_TRUE(nonFinite.IsErr());
    unchanged();

    auto negative = column.Take(-1.0F);
    EXPECT_TRUE(negative.IsErr());
    unchanged();

    auto overrun = column.Take(10.1F);
    EXPECT_TRUE(overrun.IsErr());
    unchanged();
}

TEST(DguiLayout, ContainsPointUsesHalfOpenBounds) {
    const duct::dgui::Rect rect{
        .min = duct::dgui::Vec2{.x = 10.0F, .y = 20.0F},
        .max = duct::dgui::Vec2{.x = 30.0F, .y = 40.0F},
    };

    EXPECT_TRUE(duct::dgui::ContainsPoint(rect, {.x = 10.0F, .y = 20.0F}));
    EXPECT_TRUE(duct::dgui::ContainsPoint(rect, {.x = 29.5F, .y = 39.5F}));
    EXPECT_FALSE(duct::dgui::ContainsPoint(rect, {.x = 30.0F, .y = 20.0F}));
    EXPECT_FALSE(duct::dgui::ContainsPoint(rect, {.x = 10.0F, .y = 40.0F}));
    EXPECT_FALSE(duct::dgui::ContainsPoint(rect, {.x = 9.0F, .y = 20.0F}));
    EXPECT_FALSE(duct::dgui::ContainsPoint(rect, {.x = 10.0F, .y = 19.0F}));
}

TEST(DguiLayout, ContainsPointRejectsNonFiniteInput) {
    const duct::dgui::Rect rect{
        .min = duct::dgui::Vec2{.x = 0.0F, .y = 0.0F},
        .max = duct::dgui::Vec2{.x = 10.0F, .y = 10.0F},
    };
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    EXPECT_FALSE(duct::dgui::ContainsPoint(rect, {.x = nan, .y = 5.0F}));
    EXPECT_FALSE(duct::dgui::ContainsPoint(rect, {.x = 5.0F, .y = nan}));
    EXPECT_FALSE(duct::dgui::ContainsPoint(rect, {.x = inf, .y = 5.0F}));
    EXPECT_FALSE(duct::dgui::ContainsPoint(
        duct::dgui::Rect{
            .min = duct::dgui::Vec2{.x = nan, .y = 0.0F},
            .max = duct::dgui::Vec2{.x = 10.0F, .y = 10.0F},
        },
        {.x = 5.0F, .y = 5.0F}));
    EXPECT_FALSE(duct::dgui::ContainsPoint(
        duct::dgui::Rect{
            .min = duct::dgui::Vec2{.x = 0.0F, .y = 0.0F},
            .max = duct::dgui::Vec2{.x = inf, .y = 10.0F},
        },
        {.x = 5.0F, .y = 5.0F}));
}

TEST(DguiLayout, ContainsPointRejectsEmptyAndInvertedRects) {
    const duct::dgui::Vec2 point{.x = 5.0F, .y = 5.0F};

    EXPECT_FALSE(duct::dgui::ContainsPoint(duct::dgui::Rect{.min = point, .max = point}, point));
    EXPECT_FALSE(duct::dgui::ContainsPoint(
        duct::dgui::Rect{
            .min = duct::dgui::Vec2{.x = 10.0F, .y = 10.0F},
            .max = duct::dgui::Vec2{.x = 0.0F, .y = 0.0F},
        },
        point));
}
