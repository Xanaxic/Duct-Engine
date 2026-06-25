#include "engine/ui/dgui/dgui_effects.h"
#include "engine/ui/dgui/dgui_visual_budget.h"

#include "engine/core/error/error_code.h"

#include <gtest/gtest.h>

namespace {

[[nodiscard]] auto EmptyFrame() -> duct::dgui::DguiFrameStats {
    return duct::dgui::DguiFrameStats{};
}

} // namespace

TEST(DguiVisualBudget, ResolvesBasicTier) {
    const auto quality = duct::dgui::ResolveDguiQuality(
        duct::dgui::DguiVisualBudget{.requestedTier = duct::dgui::DguiVisualTier::Basic},
        EmptyFrame());

    EXPECT_EQ(quality.activeTier, duct::dgui::DguiVisualTier::Basic);
    EXPECT_FALSE(quality.cheapShadow);
    EXPECT_FALSE(quality.textureShadow);
    EXPECT_FALSE(quality.gradient);
    EXPECT_FALSE(quality.noiseTexture);
    EXPECT_FALSE(quality.blur);
    EXPECT_FALSE(quality.animatedEffects);
    EXPECT_EQ(quality.downgradeReason, nullptr);
}

TEST(DguiVisualBudget, ResolvesRefinedTier) {
    const auto quality =
        duct::dgui::ResolveDguiQuality(duct::dgui::kEditorDefaultBudget, EmptyFrame());

    EXPECT_EQ(quality.activeTier, duct::dgui::DguiVisualTier::Refined);
    EXPECT_TRUE(quality.cheapShadow);
    EXPECT_FALSE(quality.textureShadow);
    EXPECT_TRUE(quality.gradient);
    EXPECT_FALSE(quality.noiseTexture);
    EXPECT_FALSE(quality.blur);
    EXPECT_TRUE(quality.animatedEffects);
    EXPECT_EQ(quality.downgradeReason, nullptr);
}

TEST(DguiVisualBudget, ResolvesProductTier) {
    const auto quality =
        duct::dgui::ResolveDguiQuality(duct::dgui::kProductSurfaceBudget, EmptyFrame());

    EXPECT_EQ(quality.activeTier, duct::dgui::DguiVisualTier::Product);
    EXPECT_TRUE(quality.cheapShadow);
    EXPECT_TRUE(quality.textureShadow);
    EXPECT_TRUE(quality.gradient);
    EXPECT_TRUE(quality.noiseTexture);
    EXPECT_FALSE(quality.blur);
    EXPECT_TRUE(quality.animatedEffects);
    EXPECT_EQ(quality.downgradeReason, nullptr);
}

TEST(DguiVisualBudget, ResolvesCinematicTier) {
    const auto quality = duct::dgui::ResolveDguiQuality(duct::dgui::kCinematicBudget, EmptyFrame());

    EXPECT_EQ(quality.activeTier, duct::dgui::DguiVisualTier::Cinematic);
    EXPECT_TRUE(quality.cheapShadow);
    EXPECT_TRUE(quality.textureShadow);
    EXPECT_TRUE(quality.gradient);
    EXPECT_TRUE(quality.noiseTexture);
    EXPECT_TRUE(quality.blur);
    EXPECT_TRUE(quality.animatedEffects);
    EXPECT_EQ(quality.downgradeReason, nullptr);
}

TEST(DguiVisualBudget, CinematicWithoutOffscreenBudgetDowngradesDeterministically) {
    duct::dgui::DguiVisualBudget budget = duct::dgui::kCinematicBudget;
    budget.maxOffscreenPasses = 0;
    budget.adaptiveQuality = false;

    const auto quality = duct::dgui::ResolveDguiQuality(budget, EmptyFrame());

    EXPECT_EQ(quality.activeTier, duct::dgui::DguiVisualTier::Product);
    EXPECT_FALSE(quality.blur);
    ASSERT_NE(quality.downgradeReason, nullptr);
    EXPECT_STREQ(quality.downgradeReason, "offscreen pass budget unavailable");
}

TEST(DguiVisualBudget, DowngradesWhenAdaptiveBudgetExceeded) {
    const duct::dgui::DguiFrameStats overDrawCommands{.drawCommands = 181};
    auto quality =
        duct::dgui::ResolveDguiQuality(duct::dgui::kProductSurfaceBudget, overDrawCommands);

    EXPECT_EQ(quality.activeTier, duct::dgui::DguiVisualTier::Refined);
    ASSERT_NE(quality.downgradeReason, nullptr);
    EXPECT_STREQ(quality.downgradeReason, "draw command budget exceeded");

    const duct::dgui::DguiFrameStats overVertices{.totalVertices = 50001};
    quality = duct::dgui::ResolveDguiQuality(duct::dgui::kProductSurfaceBudget, overVertices);
    EXPECT_EQ(quality.activeTier, duct::dgui::DguiVisualTier::Refined);
    EXPECT_STREQ(quality.downgradeReason, "vertex budget exceeded");

    const duct::dgui::DguiFrameStats overIndices{.totalIndices = 90001};
    quality = duct::dgui::ResolveDguiQuality(duct::dgui::kProductSurfaceBudget, overIndices);
    EXPECT_EQ(quality.activeTier, duct::dgui::DguiVisualTier::Refined);
    EXPECT_STREQ(quality.downgradeReason, "index budget exceeded");

    const duct::dgui::DguiFrameStats overTextureSwitches{.textureSwitches = 17};
    quality =
        duct::dgui::ResolveDguiQuality(duct::dgui::kProductSurfaceBudget, overTextureSwitches);
    EXPECT_EQ(quality.activeTier, duct::dgui::DguiVisualTier::Refined);
    EXPECT_STREQ(quality.downgradeReason, "texture switch budget exceeded");

    const duct::dgui::DguiFrameStats overOffscreenPasses{.offscreenPasses = 2};
    quality = duct::dgui::ResolveDguiQuality(duct::dgui::kCinematicBudget, overOffscreenPasses);
    EXPECT_EQ(quality.activeTier, duct::dgui::DguiVisualTier::Product);
    EXPECT_STREQ(quality.downgradeReason, "offscreen pass budget exceeded");
}

TEST(DguiVisualBudget, AdaptiveDisabledDoesNotDowngradeForPreviousFrame) {
    duct::dgui::DguiVisualBudget budget = duct::dgui::kProductSurfaceBudget;
    budget.adaptiveQuality = false;

    const auto quality = duct::dgui::ResolveDguiQuality(
        budget, duct::dgui::DguiFrameStats{.drawCommands = 999, .offscreenPasses = 999});

    EXPECT_EQ(quality.activeTier, duct::dgui::DguiVisualTier::Product);
    EXPECT_EQ(quality.downgradeReason, nullptr);
}

TEST(DguiVisualBudget, InvalidBudgetResolvesDeterministicallyToBasic) {
    duct::dgui::DguiVisualBudget budget = duct::dgui::kProductSurfaceBudget;
    budget.maxVertices = -1;
    budget.adaptiveQuality = false;

    const auto quality = duct::dgui::ResolveDguiQuality(budget, EmptyFrame());

    EXPECT_EQ(quality.activeTier, duct::dgui::DguiVisualTier::Basic);
    EXPECT_STREQ(quality.downgradeReason, "invalid visual budget");

    budget = duct::dgui::kProductSurfaceBudget;
    budget.maxDrawCommands = 0;

    const auto zeroQuality = duct::dgui::ResolveDguiQuality(budget, EmptyFrame());

    EXPECT_EQ(zeroQuality.activeTier, duct::dgui::DguiVisualTier::Basic);
    EXPECT_STREQ(zeroQuality.downgradeReason, "invalid visual budget");
}

TEST(DguiVisualBudget, BlurRequestRejectsInvalidInput) {
    const auto emptyRect = duct::dgui::ValidateDguiBlurRequest(duct::dgui::DguiBlurRequest{
        .screenRect =
            duct::dgui::DguiRect{
                .min = duct::dgui::DguiVec2{.x = 10.0F, .y = 10.0F},
                .max = duct::dgui::DguiVec2{.x = 10.0F, .y = 20.0F},
            },
    });
    ASSERT_TRUE(emptyRect.IsErr());
    EXPECT_EQ(emptyRect.GetError(), duct::ErrorCode::InvalidData);

    const auto badRadius = duct::dgui::ValidateDguiBlurRequest(duct::dgui::DguiBlurRequest{
        .screenRect =
            duct::dgui::DguiRect{
                .min = duct::dgui::DguiVec2{.x = 0.0F, .y = 0.0F},
                .max = duct::dgui::DguiVec2{.x = 100.0F, .y = 100.0F},
            },
        .radius = 0.0F,
    });
    ASSERT_TRUE(badRadius.IsErr());
    EXPECT_EQ(badRadius.GetError(), duct::ErrorCode::InvalidData);
}

TEST(DguiVisualBudget, BlurRequestAcceptsValidInput) {
    const auto result = duct::dgui::ValidateDguiBlurRequest(duct::dgui::DguiBlurRequest{
        .screenRect =
            duct::dgui::DguiRect{
                .min = duct::dgui::DguiVec2{.x = 0.0F, .y = 0.0F},
                .max = duct::dgui::DguiVec2{.x = 100.0F, .y = 100.0F},
            },
        .radius = 8.0F,
        .opacity = 0.35F,
    });

    EXPECT_TRUE(result.IsOk()) << result.GetMessage();
}
