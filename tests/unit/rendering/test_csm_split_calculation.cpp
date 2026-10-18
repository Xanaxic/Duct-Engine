#include "engine/rendering/pipelines/forward/cascaded_shadow_manager.h"

#include <gtest/gtest.h>
#include <limits>
#include <utility>

using duct::render_pipeline_forward::CascadedShadowManager;

TEST(CascadedShadows, PracticalSplitsUseArithmeticLogUniformMidpoints) {
    const auto result = CascadedShadowManager::CalculateSplitDepths(0.1F, 1000.0F);
    ASSERT_TRUE(result.IsOk());
    const auto& splits = result.Unwrap();
    EXPECT_NEAR(splits[0], 125.5375F, 0.0001F);
    EXPECT_NEAR(splits[1], 255.025F, 0.0001F);
    EXPECT_NEAR(splits[2], 425.0125F, 0.0001F);
    EXPECT_FLOAT_EQ(splits[3], 1000.0F);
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
