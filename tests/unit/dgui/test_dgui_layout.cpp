#include "engine/ui/dgui/dgui_layout.h"

#include <gtest/gtest.h>

#include <limits>

TEST(DguiLayout, Split3ComputesSnappedColumns) {
    const duct::dgui::DguiSplit3Desc desc{
        .rect =
            duct::dgui::DguiRect{
                .min = duct::dgui::DguiVec2{.x = 0.2F, .y = 1.4F},
                .max = duct::dgui::DguiVec2{.x = 300.2F, .y = 51.4F},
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
    const duct::dgui::DguiRect rect{
        .min = duct::dgui::DguiVec2{.x = 0.0F, .y = 0.0F},
        .max = duct::dgui::DguiVec2{.x = 100.0F, .y = 20.0F},
    };

    EXPECT_TRUE(duct::dgui::Split3(duct::dgui::DguiSplit3Desc{
                                       .rect = rect,
                                       .leftWidth = 20.0F,
                                       .rightWidth = 20.0F,
                                       .gap = -1.0F,
                                   })
                    .IsErr());
    EXPECT_TRUE(duct::dgui::Split3(duct::dgui::DguiSplit3Desc{
                                       .rect = rect,
                                       .leftWidth = 80.0F,
                                       .rightWidth = 20.0F,
                                       .gap = 1.0F,
                                   })
                    .IsErr());
}

TEST(DguiLayout, RowColumnsComputesProductRowRects) {
    const duct::dgui::DguiRowColumnsDesc desc{
        .rect =
            duct::dgui::DguiRect{
                .min = duct::dgui::DguiVec2{.x = 3.3F, .y = 7.6F},
                .max = duct::dgui::DguiVec2{.x = 503.3F, .y = 27.6F},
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
    const duct::dgui::DguiRect rect{
        .min = duct::dgui::DguiVec2{.x = 0.0F, .y = 0.0F},
        .max = duct::dgui::DguiVec2{.x = 80.0F, .y = 20.0F},
    };

    EXPECT_TRUE(duct::dgui::RowColumns(duct::dgui::DguiRowColumnsDesc{
                                           .rect = rect,
                                           .iconWidth = -1.0F,
                                           .versionWidth = 10.0F,
                                           .statusWidth = 10.0F,
                                           .chevronWidth = 10.0F,
                                           .gap = 4.0F,
                                       })
                    .IsErr());
    EXPECT_TRUE(duct::dgui::RowColumns(duct::dgui::DguiRowColumnsDesc{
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

    const auto rect = duct::dgui::SnapRectToPixelGrid(duct::dgui::DguiRect{
        .min = duct::dgui::DguiVec2{.x = 0.49F, .y = 1.51F},
        .max = duct::dgui::DguiVec2{.x = 10.50F, .y = 20.49F},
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
    const duct::dgui::DguiRect empty{
        .min = duct::dgui::DguiVec2{.x = 4.0F, .y = 8.0F},
        .max = duct::dgui::DguiVec2{.x = 4.0F, .y = 8.0F},
    };
    const duct::dgui::DguiRect inverted{
        .min = duct::dgui::DguiVec2{.x = 10.0F, .y = 10.0F},
        .max = duct::dgui::DguiVec2{.x = 2.0F, .y = 3.0F},
    };
    EXPECT_TRUE(duct::dgui::IsFiniteRect(empty));
    EXPECT_TRUE(duct::dgui::IsFiniteRect(inverted));
    EXPECT_FALSE(duct::dgui::IsFiniteNonEmptyRect(empty));
    EXPECT_FALSE(duct::dgui::IsFiniteNonEmptyRect(inverted));
}

TEST(DguiLayout, IsFiniteRectRejectsNonFiniteCorners) {
    const duct::dgui::DguiRect nanRect{
        .min = duct::dgui::DguiVec2{.x = std::numeric_limits<float>::quiet_NaN(), .y = 0.0F},
        .max = duct::dgui::DguiVec2{.x = 1.0F, .y = 1.0F},
    };
    const duct::dgui::DguiRect infRect{
        .min = duct::dgui::DguiVec2{.x = 0.0F, .y = 0.0F},
        .max = duct::dgui::DguiVec2{.x = std::numeric_limits<float>::infinity(), .y = 1.0F},
    };
    EXPECT_FALSE(duct::dgui::IsFiniteRect(nanRect));
    EXPECT_FALSE(duct::dgui::IsFiniteRect(infRect));
    EXPECT_FALSE(duct::dgui::IsFiniteNonEmptyRect(nanRect));
    EXPECT_FALSE(duct::dgui::IsFiniteNonEmptyRect(infRect));
}

TEST(DguiLayout, IsFiniteNonEmptyRectRequiresPositiveArea) {
    const duct::dgui::DguiRect area{
        .min = duct::dgui::DguiVec2{.x = 1.0F, .y = 2.0F},
        .max = duct::dgui::DguiVec2{.x = 5.0F, .y = 6.0F},
    };
    EXPECT_TRUE(duct::dgui::IsFiniteNonEmptyRect(area));
}

TEST(DguiLayout, InsetRectOffsetsEachEdge) {
    const duct::dgui::DguiRect rect{
        .min = duct::dgui::DguiVec2{.x = 10.0F, .y = 20.0F},
        .max = duct::dgui::DguiVec2{.x = 40.0F, .y = 50.0F},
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
    const duct::dgui::DguiRect outer{
        .min = duct::dgui::DguiVec2{.x = 0.0F, .y = 10.0F},
        .max = duct::dgui::DguiVec2{.x = 20.0F, .y = 30.0F},
    };
    const auto centered = duct::dgui::CenterInRect(outer, {.x = 8.0F, .y = 4.0F});
    EXPECT_FLOAT_EQ(centered.min.x, 6.0F);
    EXPECT_FLOAT_EQ(centered.min.y, 18.0F);
    EXPECT_FLOAT_EQ(centered.max.x, 14.0F);
    EXPECT_FLOAT_EQ(centered.max.y, 22.0F);
}

TEST(DguiLayout, AlignInRectHonorsStartAndEnd) {
    const duct::dgui::DguiRect outer{
        .min = duct::dgui::DguiVec2{.x = 2.0F, .y = 4.0F},
        .max = duct::dgui::DguiVec2{.x = 12.0F, .y = 14.0F},
    };
    const auto aligned = duct::dgui::AlignInRect(
        outer, {.x = 3.0F, .y = 5.0F}, duct::dgui::DguiAlign::End, duct::dgui::DguiAlign::Start);
    EXPECT_FLOAT_EQ(aligned.min.x, 9.0F);
    EXPECT_FLOAT_EQ(aligned.min.y, 4.0F);
    EXPECT_FLOAT_EQ(aligned.max.x, 12.0F);
    EXPECT_FLOAT_EQ(aligned.max.y, 9.0F);
}
