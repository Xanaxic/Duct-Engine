#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_presentation.h"

#include <gtest/gtest.h>

#include <array>
#include <span>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace {

using duct::rhi::FailedPresentationTarget;
using duct::rhi::GpuProgressValue;
using duct::rhi::NotPresentedReason;
using duct::rhi::NotPresentedTarget;
using duct::rhi::PresentationTargetHandle;
using duct::rhi::PresentationTargetSubmitOutcome;
using duct::rhi::PresentedTarget;
using duct::rhi::SubmittedPresentationBatch;

static_assert(!std::is_copy_constructible_v<duct::rhi::PresentationBatch>);
static_assert(!std::is_copy_assignable_v<duct::rhi::PresentationBatch>);
static_assert(std::is_move_constructible_v<duct::rhi::PresentationBatch>);
static_assert(std::is_move_assignable_v<duct::rhi::PresentationBatch>);
static_assert(!std::is_copy_constructible_v<duct::rhi::RHIDeviceCreateResult>);
static_assert(std::is_move_constructible_v<duct::rhi::RHIDeviceCreateResult>);

TEST(RhiPresentation, PublicTargetHandleIsGenerationChecked) {
    const PresentationTargetHandle first{2, 4};
    const PresentationTargetHandle nextGeneration{2, 5};

    EXPECT_TRUE(first.IsValid());
    EXPECT_NE(first, nextGeneration);
    EXPECT_NE(duct::rhi::Hash(first), duct::rhi::Hash(nextGeneration));
}

TEST(RhiPresentation, SubmittedBatchRequiresValidCommonProgress) {
    const PresentationTargetHandle target{0, 1};
    std::vector<PresentationTargetSubmitOutcome> outcomes;
    outcomes.emplace_back(PresentedTarget{.target = target, .width = 1280, .height = 720});

    auto submitted =
        SubmittedPresentationBatch::Create({}, std::span(&target, 1), std::move(outcomes));

    ASSERT_TRUE(submitted.IsErr());
    EXPECT_EQ(submitted.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(RhiPresentation, SubmittedBatchRequiresOneOutcomePerAcquiredTarget) {
    const PresentationTargetHandle primary{0, 1};
    const PresentationTargetHandle follower{1, 1};
    const std::array acquired{primary, follower};
    std::vector<PresentationTargetSubmitOutcome> outcomes;
    outcomes.emplace_back(PresentedTarget{.target = primary, .width = 1280, .height = 720});

    auto submitted =
        SubmittedPresentationBatch::Create(GpuProgressValue{7}, acquired, std::move(outcomes));

    ASSERT_TRUE(submitted.IsErr());
    EXPECT_EQ(submitted.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(RhiPresentation, SubmittedBatchRejectsDuplicateTargetOutcomes) {
    const PresentationTargetHandle primary{0, 1};
    std::vector<PresentationTargetSubmitOutcome> outcomes;
    outcomes.emplace_back(PresentedTarget{.target = primary, .width = 1280, .height = 720});
    outcomes.emplace_back(
        NotPresentedTarget{.target = primary, .reason = NotPresentedReason::OutOfDate});

    auto submitted = SubmittedPresentationBatch::Create(GpuProgressValue{9}, std::span(&primary, 1),
                                                        std::move(outcomes));

    ASSERT_TRUE(submitted.IsErr());
    EXPECT_EQ(submitted.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(RhiPresentation, PresentedTargetRequiresExactNonZeroExtent) {
    const PresentationTargetHandle primary{0, 1};
    std::vector<PresentationTargetSubmitOutcome> outcomes;
    outcomes.emplace_back(PresentedTarget{.target = primary, .width = 0, .height = 720});

    auto submitted = SubmittedPresentationBatch::Create(
        GpuProgressValue{11}, std::span(&primary, 1), std::move(outcomes));

    ASSERT_TRUE(submitted.IsErr());
    EXPECT_EQ(submitted.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(RhiPresentation, SubmittedBatchPreservesTargetOrderAndFacts) {
    const PresentationTargetHandle primary{0, 1};
    const PresentationTargetHandle follower{1, 3};
    const std::array acquired{primary, follower};
    std::vector<PresentationTargetSubmitOutcome> outcomes;
    outcomes.emplace_back(
        PresentedTarget{.target = primary, .width = 1920, .height = 1080, .suboptimal = true});
    outcomes.emplace_back(
        NotPresentedTarget{.target = follower, .reason = NotPresentedReason::StillDrawing});

    auto submitted =
        SubmittedPresentationBatch::Create(GpuProgressValue{13}, acquired, std::move(outcomes));

    ASSERT_TRUE(submitted.IsOk());
    EXPECT_EQ(submitted.Unwrap().Progress(), GpuProgressValue{13});
    const auto facts = submitted.Unwrap().TargetOutcomes();
    ASSERT_EQ(facts.size(), 2U);
    EXPECT_TRUE(std::holds_alternative<PresentedTarget>(facts[0]));
    EXPECT_TRUE(std::holds_alternative<NotPresentedTarget>(facts[1]));
}

TEST(RhiPresentation, OneTargetBatchCarriesCommonProgressAndExactPresentedExtent) {
    const PresentationTargetHandle primary{0, 1};
    std::vector<PresentationTargetSubmitOutcome> outcomes;
    outcomes.emplace_back(PresentedTarget{.target = primary, .width = 2560, .height = 1440});

    auto submitted = SubmittedPresentationBatch::Create(
        GpuProgressValue{17}, std::span(&primary, 1), std::move(outcomes));

    ASSERT_TRUE(submitted.IsOk());
    EXPECT_EQ(submitted.Unwrap().Progress(), GpuProgressValue{17});
    const auto facts = submitted.Unwrap().TargetOutcomes();
    ASSERT_EQ(facts.size(), 1U);
    const auto* presented = std::get_if<PresentedTarget>(&facts.front());
    ASSERT_NE(presented, nullptr);
    EXPECT_EQ(presented->target, primary);
    EXPECT_EQ(presented->width, 2560U);
    EXPECT_EQ(presented->height, 1440U);
}

TEST(RhiPresentation, FourTargetBatchRequiresOneCompleteOutcomeSet) {
    const std::array acquired{
        PresentationTargetHandle{0, 1},
        PresentationTargetHandle{1, 3},
        PresentationTargetHandle{2, 2},
        PresentationTargetHandle{3, 7},
    };
    std::vector<PresentationTargetSubmitOutcome> outcomes;
    outcomes.emplace_back(PresentedTarget{.target = acquired[0], .width = 1920, .height = 1080});
    outcomes.emplace_back(PresentedTarget{.target = acquired[1], .width = 1280, .height = 720});
    outcomes.emplace_back(NotPresentedTarget{
        .target = acquired[2],
        .reason = NotPresentedReason::StillDrawing,
    });
    outcomes.emplace_back(FailedPresentationTarget{
        .target = acquired[3],
        .failure = duct::Error(duct::ErrorCode::BackendFailure, "target-local present failure",
                               duct::ErrorSubsystem::Rendering),
    });

    auto submitted =
        SubmittedPresentationBatch::Create(GpuProgressValue{23}, acquired, std::move(outcomes));

    ASSERT_TRUE(submitted.IsOk());
    EXPECT_EQ(submitted.Unwrap().Progress(), GpuProgressValue{23});
    const auto facts = submitted.Unwrap().TargetOutcomes();
    ASSERT_EQ(facts.size(), acquired.size());
    EXPECT_TRUE(std::holds_alternative<PresentedTarget>(facts[0]));
    EXPECT_TRUE(std::holds_alternative<PresentedTarget>(facts[1]));
    EXPECT_TRUE(std::holds_alternative<NotPresentedTarget>(facts[2]));
    EXPECT_TRUE(std::holds_alternative<FailedPresentationTarget>(facts[3]));
}

TEST(RhiPresentation, CompleteSizedOutcomeSetRejectsForeignTargetSubstitution) {
    const std::array acquired{
        PresentationTargetHandle{0, 1},
        PresentationTargetHandle{1, 1},
    };
    std::vector<PresentationTargetSubmitOutcome> outcomes;
    outcomes.emplace_back(PresentedTarget{.target = acquired[0], .width = 1920, .height = 1080});
    outcomes.emplace_back(PresentedTarget{
        .target = PresentationTargetHandle{2, 1},
        .width = 1280,
        .height = 720,
    });

    auto submitted =
        SubmittedPresentationBatch::Create(GpuProgressValue{29}, acquired, std::move(outcomes));

    ASSERT_TRUE(submitted.IsErr());
    EXPECT_EQ(submitted.GetError().Code(), duct::ErrorCode::InvalidData);
}

} // namespace
