#include "engine/rendering/rhi/presentation_target_retirement_internal.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <span>
#include <type_traits>
#include <utility>

namespace {

using duct::ErrorCode;
using duct::platform::WindowId;
using duct::rhi::GpuProgressValue;
using duct::rhi::detail::BackendPollablePresentCompletionEvidence;
using duct::rhi::detail::BackendPresentationRetirementServiceEvidence;
using duct::rhi::detail::BackendPresentationRetirementServiceMode;
using duct::rhi::detail::BackendPresentationTargetPacingRole;
using duct::rhi::detail::BackendPresentationTargetRegistry;
using duct::rhi::detail::BackendPresentationTargetRetirementKey;
using duct::rhi::detail::BackendPresentationTargetRetirementTracker;
using duct::rhi::detail::BackendPresentationWsiRetirementMode;

[[nodiscard]] constexpr auto MakeKey(std::uint64_t serial, std::uint32_t index,
                                     std::uint32_t generation = 1)
    -> BackendPresentationTargetRetirementKey {
    return {
        .serial = serial,
        .index = index,
        .generation = generation,
    };
}

[[nodiscard]] auto MakeTracker(std::uint32_t capacity)
    -> BackendPresentationTargetRetirementTracker {
    auto result = BackendPresentationTargetRetirementTracker::Create(capacity);
    if (result.IsErr()) {
        ADD_FAILURE() << result.GetError().Message();
    }
    return std::move(result).Unwrap();
}

TEST(PresentationTargetRetirement, RejectsZeroCapacityAndUnknownWsiMode) {
    auto zeroCapacity = BackendPresentationTargetRetirementTracker::Create(0);
    ASSERT_TRUE(zeroCapacity.IsErr());
    EXPECT_EQ(zeroCapacity.GetError().Code(), ErrorCode::InvalidData);

    auto tracker = MakeTracker(2);
    auto unknown = tracker.Enqueue({
        .key = MakeKey(1, 0),
        .wsiMode = static_cast<BackendPresentationWsiRetirementMode>(0xFF),
    });
    ASSERT_TRUE(unknown.IsErr());
    EXPECT_EQ(unknown.GetError().Code(), ErrorCode::InvalidData);

    auto missingPollIdentity = tracker.Enqueue({
        .key = MakeKey(2, 0),
        .wsiMode = BackendPresentationWsiRetirementMode::PollableCompletion,
    });
    ASSERT_TRUE(missingPollIdentity.IsErr());
    EXPECT_EQ(missingPollIdentity.GetError().Code(), ErrorCode::InvalidData);

    auto forbiddenIdentity = tracker.Enqueue({
        .key = MakeKey(3, 0),
        .wsiMode = BackendPresentationWsiRetirementMode::AlreadyComplete,
        .wsiCompletionIdentity = 1,
    });
    ASSERT_TRUE(forbiddenIdentity.IsErr());
    EXPECT_EQ(forbiddenIdentity.GetError().Code(), ErrorCode::InvalidData);

    auto unknownService =
        tracker.Service(static_cast<BackendPresentationRetirementServiceMode>(0xFF), {});
    ASSERT_TRUE(unknownService.IsErr());
    EXPECT_EQ(unknownService.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(tracker.OutstandingTicketCount(), 0U);
}

TEST(PresentationTargetRetirement, NeverSubmittedOrPresentedTargetIsImmediatelyReady) {
    auto tracker = MakeTracker(2);
    const auto key = MakeKey(1, 0);
    ASSERT_TRUE(tracker
                    .Enqueue({
                        .key = key,
                        .lastGpuProgress = {},
                        .wsiMode = BackendPresentationWsiRetirementMode::AlreadyComplete,
                    })
                    .IsOk());

    auto service = tracker.Service(BackendPresentationRetirementServiceMode::PollOnly, {});
    ASSERT_TRUE(service.IsOk()) << service.GetError().Message();
    ASSERT_EQ(service.Unwrap().readyForDestruction.size(), 1U);
    EXPECT_EQ(service.Unwrap().readyForDestruction[0], key);
    EXPECT_FALSE(service.Unwrap().presentQueueDrainRequired);

    ASSERT_TRUE(tracker.AcknowledgeDestruction(key).IsOk());
    EXPECT_TRUE(tracker.ValidateEmpty("device shutdown").IsOk());
}

TEST(PresentationTargetRetirement, ComposesWithRegistryRetiringQuarantine) {
    BackendPresentationTargetRegistry registry;
    const WindowId windowId{.index = 1, .generation = 1};
    auto reserved = registry.ReserveCreation(
        windowId, BackendPresentationTargetPacingRole::PrimaryFramePacer, "primary");
    ASSERT_TRUE(reserved.IsOk()) << reserved.GetError().Message();
    ASSERT_TRUE(registry.CommitCreation(reserved.Unwrap()).IsOk());

    auto key = registry.BeginRetirement(reserved.Unwrap());
    ASSERT_TRUE(key.IsOk()) << key.GetError().Message();
    auto tracker = MakeTracker(2);
    ASSERT_TRUE(tracker
                    .Enqueue({
                        .key = key.Unwrap(),
                        .wsiMode = BackendPresentationWsiRetirementMode::AlreadyComplete,
                    })
                    .IsOk());

    auto service = tracker.Service(BackendPresentationRetirementServiceMode::PollOnly, {});
    ASSERT_TRUE(service.IsOk()) << service.GetError().Message();
    ASSERT_EQ(service.Unwrap().readyForDestruction.size(), 1U);
    ASSERT_TRUE(tracker.AcknowledgeDestruction(key.Unwrap()).IsOk());
    ASSERT_TRUE(registry.CompleteRetirement(key.Unwrap()).IsOk());
    EXPECT_TRUE(tracker.ValidateEmpty("device shutdown").IsOk());
    EXPECT_TRUE(registry.ValidateEmpty("device shutdown").IsOk());
}

TEST(PresentationTargetRetirement, RequiresBothGpuAndPollablePresentCompletion) {
    auto tracker = MakeTracker(2);
    const auto key = MakeKey(1, 0);
    ASSERT_TRUE(tracker
                    .Enqueue({
                        .key = key,
                        .lastGpuProgress = GpuProgressValue{7},
                        .wsiMode = BackendPresentationWsiRetirementMode::PollableCompletion,
                        .wsiCompletionIdentity = 41,
                    })
                    .IsOk());

    auto gpuOnly = tracker.Service(BackendPresentationRetirementServiceMode::PollOnly,
                                   {.completedGpuProgress = GpuProgressValue{7}});
    ASSERT_TRUE(gpuOnly.IsOk()) << gpuOnly.GetError().Message();
    EXPECT_TRUE(gpuOnly.Unwrap().readyForDestruction.empty());

    const std::array presentEvidence{BackendPollablePresentCompletionEvidence{
        .key = key,
        .completionIdentity = 41,
    }};
    auto dualComplete =
        tracker.Service(BackendPresentationRetirementServiceMode::PollOnly,
                        {.completedPollablePresentations = std::span{presentEvidence}});
    ASSERT_TRUE(dualComplete.IsOk()) << dualComplete.GetError().Message();
    ASSERT_EQ(dualComplete.Unwrap().readyForDestruction.size(), 1U);
    EXPECT_EQ(dualComplete.Unwrap().readyForDestruction[0], key);
}

TEST(PresentationTargetRetirement, PresentCompletionAloneDoesNotRetireGpuWork) {
    auto tracker = MakeTracker(2);
    const auto key = MakeKey(1, 0);
    ASSERT_TRUE(tracker
                    .Enqueue({
                        .key = key,
                        .lastGpuProgress = GpuProgressValue{9},
                        .wsiMode = BackendPresentationWsiRetirementMode::PollableCompletion,
                        .wsiCompletionIdentity = 71,
                    })
                    .IsOk());

    const std::array presentEvidence{BackendPollablePresentCompletionEvidence{
        .key = key,
        .completionIdentity = 71,
    }};
    auto presentOnly =
        tracker.Service(BackendPresentationRetirementServiceMode::PollOnly,
                        {.completedPollablePresentations = std::span{presentEvidence}});
    ASSERT_TRUE(presentOnly.IsOk()) << presentOnly.GetError().Message();
    EXPECT_TRUE(presentOnly.Unwrap().readyForDestruction.empty());

    auto dualComplete = tracker.Service(BackendPresentationRetirementServiceMode::PollOnly,
                                        {.completedGpuProgress = GpuProgressValue{9}});
    ASSERT_TRUE(dualComplete.IsOk()) << dualComplete.GetError().Message();
    ASSERT_EQ(dualComplete.Unwrap().readyForDestruction.size(), 1U);
    EXPECT_EQ(dualComplete.Unwrap().readyForDestruction[0], key);
}

TEST(PresentationTargetRetirement, PollOnlyReportsButCannotCompleteSharedQueueDrain) {
    auto tracker = MakeTracker(2);
    const auto key = MakeKey(1, 0);
    ASSERT_TRUE(tracker
                    .Enqueue({
                        .key = key,
                        .lastGpuProgress = GpuProgressValue{5},
                        .wsiMode = BackendPresentationWsiRetirementMode::SharedPresentQueueDrain,
                    })
                    .IsOk());

    auto poll = tracker.Service(BackendPresentationRetirementServiceMode::PollOnly,
                                {.completedGpuProgress = GpuProgressValue{5}});
    ASSERT_TRUE(poll.IsOk()) << poll.GetError().Message();
    EXPECT_TRUE(poll.Unwrap().readyForDestruction.empty());
    EXPECT_TRUE(poll.Unwrap().presentQueueDrainRequired);

    auto hiddenDrain = tracker.Service(BackendPresentationRetirementServiceMode::PollOnly,
                                       {.sharedPresentQueueDrainCompleted = true});
    ASSERT_TRUE(hiddenDrain.IsErr());
    EXPECT_EQ(hiddenDrain.GetError().Code(), ErrorCode::InvalidData);

    auto stillPending = tracker.Service(BackendPresentationRetirementServiceMode::PollOnly, {});
    ASSERT_TRUE(stillPending.IsOk()) << stillPending.GetError().Message();
    EXPECT_TRUE(stillPending.Unwrap().readyForDestruction.empty());
    EXPECT_TRUE(stillPending.Unwrap().presentQueueDrainRequired);
}

TEST(PresentationTargetRetirement, ExplicitSharedQueueDrainCompletesOnlyGpuReadyTickets) {
    auto tracker = MakeTracker(3);
    const auto first = MakeKey(1, 0);
    const auto second = MakeKey(2, 1);
    ASSERT_TRUE(tracker
                    .Enqueue({
                        .key = first,
                        .lastGpuProgress = GpuProgressValue{3},
                        .wsiMode = BackendPresentationWsiRetirementMode::SharedPresentQueueDrain,
                    })
                    .IsOk());
    ASSERT_TRUE(tracker
                    .Enqueue({
                        .key = second,
                        .lastGpuProgress = GpuProgressValue{8},
                        .wsiMode = BackendPresentationWsiRetirementMode::SharedPresentQueueDrain,
                    })
                    .IsOk());

    auto drained = tracker.Service(
        BackendPresentationRetirementServiceMode::AllowPresentQueueDrain,
        {.completedGpuProgress = GpuProgressValue{3}, .sharedPresentQueueDrainCompleted = true});
    ASSERT_TRUE(drained.IsOk()) << drained.GetError().Message();
    ASSERT_EQ(drained.Unwrap().readyForDestruction.size(), 1U);
    EXPECT_EQ(drained.Unwrap().readyForDestruction[0], first);
    EXPECT_FALSE(drained.Unwrap().presentQueueDrainRequired);

    ASSERT_TRUE(tracker.AcknowledgeDestruction(first).IsOk());
    auto secondGpu = tracker.Service(BackendPresentationRetirementServiceMode::PollOnly,
                                     {.completedGpuProgress = GpuProgressValue{8}});
    ASSERT_TRUE(secondGpu.IsOk()) << secondGpu.GetError().Message();
    ASSERT_EQ(secondGpu.Unwrap().readyForDestruction.size(), 1U);
    EXPECT_EQ(secondGpu.Unwrap().readyForDestruction[0], second);
}

TEST(PresentationTargetRetirement, InvalidEvidenceIsTransactionalAndIdentityChecked) {
    auto tracker = MakeTracker(3);
    const auto first = MakeKey(1, 0);
    const auto second = MakeKey(2, 1);
    ASSERT_TRUE(tracker
                    .Enqueue({
                        .key = first,
                        .lastGpuProgress = GpuProgressValue{4},
                        .wsiMode = BackendPresentationWsiRetirementMode::PollableCompletion,
                        .wsiCompletionIdentity = 100,
                    })
                    .IsOk());
    ASSERT_TRUE(tracker
                    .Enqueue({
                        .key = second,
                        .lastGpuProgress = GpuProgressValue{4},
                        .wsiMode = BackendPresentationWsiRetirementMode::PollableCompletion,
                        .wsiCompletionIdentity = 200,
                    })
                    .IsOk());

    const std::array invalidEvidence{
        BackendPollablePresentCompletionEvidence{.key = first, .completionIdentity = 100},
        BackendPollablePresentCompletionEvidence{.key = second, .completionIdentity = 201},
    };
    auto invalid = tracker.Service(BackendPresentationRetirementServiceMode::PollOnly,
                                   {.completedGpuProgress = GpuProgressValue{4},
                                    .completedPollablePresentations = std::span{invalidEvidence}});
    ASSERT_TRUE(invalid.IsErr());
    EXPECT_EQ(invalid.GetError().Code(), ErrorCode::InvalidData);

    const std::array firstOnly{BackendPollablePresentCompletionEvidence{
        .key = first,
        .completionIdentity = 100,
    }};
    auto noPartialGpuUpdate =
        tracker.Service(BackendPresentationRetirementServiceMode::PollOnly,
                        {.completedPollablePresentations = std::span{firstOnly}});
    ASSERT_TRUE(noPartialGpuUpdate.IsOk()) << noPartialGpuUpdate.GetError().Message();
    EXPECT_TRUE(noPartialGpuUpdate.Unwrap().readyForDestruction.empty());

    auto completeFirst = tracker.Service(BackendPresentationRetirementServiceMode::PollOnly,
                                         {.completedGpuProgress = GpuProgressValue{4}});
    ASSERT_TRUE(completeFirst.IsOk()) << completeFirst.GetError().Message();
    ASSERT_EQ(completeFirst.Unwrap().readyForDestruction.size(), 1U);
    EXPECT_EQ(completeFirst.Unwrap().readyForDestruction[0], first);
}

TEST(PresentationTargetRetirement, CapacityIncludesReadyTicketsUntilDestructionAcknowledged) {
    auto tracker = MakeTracker(1);
    const auto first = MakeKey(1, 0);
    ASSERT_TRUE(tracker
                    .Enqueue({
                        .key = first,
                        .wsiMode = BackendPresentationWsiRetirementMode::AlreadyComplete,
                    })
                    .IsOk());

    auto duplicate = tracker.Enqueue({
        .key = first,
        .wsiMode = BackendPresentationWsiRetirementMode::AlreadyComplete,
    });
    ASSERT_TRUE(duplicate.IsErr());
    EXPECT_EQ(duplicate.GetError().Code(), ErrorCode::AlreadyExists);

    auto reusedSlot = tracker.Enqueue({
        .key = MakeKey(2, 0, 2),
        .wsiMode = BackendPresentationWsiRetirementMode::AlreadyComplete,
    });
    ASSERT_TRUE(reusedSlot.IsErr());
    EXPECT_EQ(reusedSlot.GetError().Code(), ErrorCode::InvalidState);

    auto exhausted = tracker.Enqueue({
        .key = MakeKey(2, 1),
        .wsiMode = BackendPresentationWsiRetirementMode::AlreadyComplete,
    });
    ASSERT_TRUE(exhausted.IsErr());
    EXPECT_EQ(exhausted.GetError().Code(), ErrorCode::PoolExhausted);

    ASSERT_TRUE(tracker.AcknowledgeDestruction(first).IsOk());
    EXPECT_TRUE(tracker
                    .Enqueue({
                        .key = MakeKey(2, 1),
                        .wsiMode = BackendPresentationWsiRetirementMode::AlreadyComplete,
                    })
                    .IsOk());
}

TEST(PresentationTargetRetirement, RejectsPrematureOrStaleDestructionAndProgressRegression) {
    auto tracker = MakeTracker(2);
    const auto key = MakeKey(1, 0);
    ASSERT_TRUE(tracker
                    .Enqueue({
                        .key = key,
                        .lastGpuProgress = GpuProgressValue{12},
                        .wsiMode = BackendPresentationWsiRetirementMode::AlreadyComplete,
                    })
                    .IsOk());

    auto premature = tracker.AcknowledgeDestruction(key);
    ASSERT_TRUE(premature.IsErr());
    EXPECT_EQ(premature.GetError().Code(), ErrorCode::InvalidState);

    ASSERT_TRUE(tracker
                    .Service(BackendPresentationRetirementServiceMode::PollOnly,
                             {.completedGpuProgress = GpuProgressValue{12}})
                    .IsOk());
    auto regression = tracker.Service(BackendPresentationRetirementServiceMode::PollOnly,
                                      {.completedGpuProgress = GpuProgressValue{11}});
    ASSERT_TRUE(regression.IsErr());
    EXPECT_EQ(regression.GetError().Code(), ErrorCode::InvalidData);

    ASSERT_TRUE(tracker.AcknowledgeDestruction(key).IsOk());
    auto stale = tracker.AcknowledgeDestruction(key);
    ASSERT_TRUE(stale.IsErr());
    EXPECT_EQ(stale.GetError().Code(), ErrorCode::InvalidData);

    auto unnecessaryDrain =
        tracker.Service(BackendPresentationRetirementServiceMode::AllowPresentQueueDrain,
                        {.sharedPresentQueueDrainCompleted = true});
    ASSERT_TRUE(unnecessaryDrain.IsErr());
    EXPECT_EQ(unnecessaryDrain.GetError().Code(), ErrorCode::InvalidState);
}

static_assert(std::is_trivially_copyable_v<BackendPollablePresentCompletionEvidence>);

} // namespace
