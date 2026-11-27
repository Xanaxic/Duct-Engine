#include "engine/rendering/pipelines/forward/cascaded_shadow_manager.h"

#include <gtest/gtest.h>
#include <limits>
#include <utility>

using duct::render_pipeline_forward::CascadedShadowManager;

TEST(CascadedShadows, PracticalSplitsBudgetTheCourtyardInsteadOfTheCameraNearPlane) {
    const auto result = CascadedShadowManager::CalculateSplitDepths(0.1F, 100.0F);
    ASSERT_TRUE(result.IsOk());
    const auto& splits = result.Unwrap();
    EXPECT_GE(splits[0], 8.0F);
    EXPECT_LE(splits[0], 10.0F);
    EXPECT_GE(splits[1], 22.0F);
    EXPECT_LE(splits[1], 28.0F);
    EXPECT_LT(splits[1], splits[2]);
    EXPECT_FLOAT_EQ(splits[3], 100.0F);
}

TEST(CascadedShadows, TinyCameraNearChangesOnlyTheUniformPartOfPracticalSplits) {
    const auto near = CascadedShadowManager::CalculateSplitDepths(0.1F, 100.0F);
    const auto closer = CascadedShadowManager::CalculateSplitDepths(0.01F, 100.0F);
    ASSERT_TRUE(near.IsOk());
    ASSERT_TRUE(closer.IsOk());
    EXPECT_LT(near.Unwrap()[0] - closer.Unwrap()[0], 0.025F);
    EXPECT_GT(near.Unwrap()[0], closer.Unwrap()[0]);
}

TEST(CascadedShadows, ShortCoverageUsesTheActualNearPlane) {
    const auto result = CascadedShadowManager::CalculateSplitDepths(0.01F, 0.3F);
    ASSERT_TRUE(result.IsOk());
    const auto& splits = result.Unwrap();
    EXPECT_GT(splits[0], 0.01F);
    EXPECT_LT(splits[0], splits[1]);
    EXPECT_LT(splits[1], splits[2]);
    EXPECT_LT(splits[2], splits[3]);
    EXPECT_FLOAT_EQ(splits[3], 0.3F);
}

TEST(CascadedShadows, InvalidClipRangeIsRejected) {
    for (const auto range :
         {std::pair{0.0F, 1000.0F}, std::pair{-1.0F, 1000.0F}, std::pair{1.0F, 1.0F},
          std::pair{10.0F, 1.0F}, std::pair{0.1F, std::numeric_limits<float>::infinity()}}) {
        SCOPED_TRACE(::testing::Message() << range.first << " / " << range.second);
        const auto result = CascadedShadowManager::CalculateSplitDepths(range.first, range.second);
        ASSERT_TRUE(result.IsErr());
        EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    }
}
