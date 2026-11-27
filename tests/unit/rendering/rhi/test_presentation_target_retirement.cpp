#include "engine/rendering/rhi/presentation_target_retirement_internal.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <span>
#include <type_traits>
#include <utility>

namespace {

using duct::ErrorCode;
using duct::rhi::GpuProgressValue;
using duct::rhi::detail::PresentationRetirementEvidence;
using duct::rhi::detail::PresentationRetirementId;
using duct::rhi::detail::PresentationRetirementMode;
using duct::rhi::detail::PresentationRetirementRequest;
using duct::rhi::detail::PresentationRetirementTracker;
using duct::rhi::detail::PresentCompletionEvidence;
using duct::rhi::detail::WsiRetirementMode;

[[nodiscard]] auto MakeTracker(std::uint32_t capacity) -> PresentationRetirementTracker {
    auto result = PresentationRetirementTracker::Create(capacity);
    if (result.IsErr()) {
        ADD_FAILURE() << result.GetError().Message();
    }
    return std::move(result).Unwrap();
}

[[nodiscard]] auto ReserveAndCommit(PresentationRetirementTracker& tracker,
                                    PresentationRetirementRequest request)
    -> PresentationRetirementId {
    auto reservation = tracker.Reserve(request);
    if (reservation.IsErr()) {
        ADD_FAILURE() << reservation.GetError().Message();
        return {};
    }
    const PresentationRetirementId id = reservation.Unwrap();
    auto commit = tracker.CommitReservation(id);
    if (commit.IsErr()) {
        ADD_FAILURE() << commit.GetError().Message();
        return {};
    }
    return id;
}

TEST(PresentationResourceRetirement, RejectsZeroCapacityAndInvalidWsiRequests) {
    auto zeroCapacity = PresentationRetirementTracker::Create(0);
    ASSERT_TRUE(zeroCapacity.IsErr());
    EXPECT_EQ(zeroCapacity.GetError().Code(), ErrorCode::InvalidData);

    auto tracker = MakeTracker(2);
    auto unknown = tracker.Reserve({
        .wsiMode = static_cast<WsiRetirementMode>(0xFF),
    });
    ASSERT_TRUE(unknown.IsErr());
    EXPECT_EQ(unknown.GetError().Code(), ErrorCode::InvalidData);

    auto missingPollIdentity = tracker.Reserve({
        .wsiMode = WsiRetirementMode::PollableCompletion,
    });
    ASSERT_TRUE(missingPollIdentity.IsErr());
    EXPECT_EQ(missingPollIdentity.GetError().Code(), ErrorCode::InvalidData);

    auto forbiddenIdentity = tracker.Reserve({
        .wsiMode = WsiRetirementMode::AlreadyComplete,
        .wsiCompletionIdentity = 1,
    });
    ASSERT_TRUE(forbiddenIdentity.IsErr());
    EXPECT_EQ(forbiddenIdentity.GetError().Code(), ErrorCode::InvalidData);

    auto unknownService = tracker.Service(static_cast<PresentationRetirementMode>(0xFF), {});
    ASSERT_TRUE(unknownService.IsErr());
    EXPECT_EQ(unknownService.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(tracker.OutstandingRetirementCount(), 0U);
}

TEST(PresentationResourceRetirement, ReservationConsumesCapacityUntilCommittedOrCancelled) {
    auto tracker = MakeTracker(1);
    auto reservation = tracker.Reserve({});
    ASSERT_TRUE(reservation.IsOk()) << reservation.GetError().Message();
    const PresentationRetirementId id = reservation.Unwrap();
    EXPECT_TRUE(id.IsValid());
    EXPECT_EQ(tracker.OutstandingRetirementCount(), 1U);

    auto exhausted = tracker.Reserve({});
    ASSERT_TRUE(exhausted.IsErr());
    EXPECT_EQ(exhausted.GetError().Code(), ErrorCode::PoolExhausted);

    auto service = tracker.Service(PresentationRetirementMode::PollOnly, {});
    ASSERT_TRUE(service.IsOk()) << service.GetError().Message();
    EXPECT_TRUE(service.Unwrap().readyForDestruction.empty());
    EXPECT_EQ(service.Unwrap().outstandingRetirementCount, 1U);

    ASSERT_TRUE(tracker.CancelReservation(id).IsOk());
    EXPECT_EQ(tracker.OutstandingRetirementCount(), 0U);
    auto staleCommit = tracker.CommitReservation(id);
    ASSERT_TRUE(staleCommit.IsErr());
    EXPECT_EQ(staleCommit.GetError().Code(), ErrorCode::InvalidData);

    auto committed = tracker.Reserve({});
    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    ASSERT_TRUE(tracker.CommitReservation(committed.Unwrap()).IsOk());
    auto cancelCommitted = tracker.CancelReservation(committed.Unwrap());
    ASSERT_TRUE(cancelCommitted.IsErr());
    EXPECT_EQ(cancelCommitted.GetError().Code(), ErrorCode::InvalidState);
}

TEST(PresentationResourceRetirement, NeverSubmittedOrPresentedResourceIsImmediatelyReady) {
    auto tracker = MakeTracker(2);
    const PresentationRetirementId id = ReserveAndCommit(tracker, {});
    ASSERT_TRUE(id.IsValid());

    auto service = tracker.Service(PresentationRetirementMode::PollOnly, {});
    ASSERT_TRUE(service.IsOk()) << service.GetError().Message();
    ASSERT_EQ(service.Unwrap().readyForDestruction.size(), 1U);
    EXPECT_EQ(service.Unwrap().readyForDestruction[0], id);
    EXPECT_FALSE(service.Unwrap().presentQueueDrainRequired);

    ASSERT_TRUE(tracker.AcknowledgeDestruction(id).IsOk());
    EXPECT_TRUE(tracker.ValidateEmpty("device shutdown").IsOk());
}

TEST(PresentationResourceRetirement, RequiresBothGpuAndPollablePresentCompletion) {
    auto tracker = MakeTracker(2);
    const PresentationRetirementId id =
        ReserveAndCommit(tracker, {
                                      .lastGpuProgress = GpuProgressValue{7},
                                      .wsiMode = WsiRetirementMode::PollableCompletion,
                                      .wsiCompletionIdentity = 41,
                                  });

    auto gpuOnly = tracker.Service(PresentationRetirementMode::PollOnly,
                                   {.completedGpuProgress = GpuProgressValue{7}});
    ASSERT_TRUE(gpuOnly.IsOk()) << gpuOnly.GetError().Message();
    EXPECT_TRUE(gpuOnly.Unwrap().readyForDestruction.empty());

    const std::array presentEvidence{PresentCompletionEvidence{
        .id = id,
        .completionIdentity = 41,
    }};
    auto dualComplete =
        tracker.Service(PresentationRetirementMode::PollOnly,
                        {.completedPollablePresentations = std::span{presentEvidence}});
    ASSERT_TRUE(dualComplete.IsOk()) << dualComplete.GetError().Message();
    ASSERT_EQ(dualComplete.Unwrap().readyForDestruction.size(), 1U);
    EXPECT_EQ(dualComplete.Unwrap().readyForDestruction[0], id);
}

TEST(PresentationResourceRetirement, PresentCompletionAloneDoesNotRetireGpuWork) {
    auto tracker = MakeTracker(2);
    const PresentationRetirementId id =
        ReserveAndCommit(tracker, {
                                      .lastGpuProgress = GpuProgressValue{9},
                                      .wsiMode = WsiRetirementMode::PollableCompletion,
                                      .wsiCompletionIdentity = 71,
                                  });

    const std::array presentEvidence{PresentCompletionEvidence{
        .id = id,
        .completionIdentity = 71,
    }};
    auto presentOnly =
        tracker.Service(PresentationRetirementMode::PollOnly,
                        {.completedPollablePresentations = std::span{presentEvidence}});
    ASSERT_TRUE(presentOnly.IsOk()) << presentOnly.GetError().Message();
    EXPECT_TRUE(presentOnly.Unwrap().readyForDestruction.empty());

    auto dualComplete = tracker.Service(PresentationRetirementMode::PollOnly,
                                        {.completedGpuProgress = GpuProgressValue{9}});
    ASSERT_TRUE(dualComplete.IsOk()) << dualComplete.GetError().Message();
    ASSERT_EQ(dualComplete.Unwrap().readyForDestruction.size(), 1U);
    EXPECT_EQ(dualComplete.Unwrap().readyForDestruction[0], id);
}

TEST(PresentationResourceRetirement, PollOnlyReportsButCannotCompleteSharedQueueDrain) {
    auto tracker = MakeTracker(2);
    const PresentationRetirementId id =
        ReserveAndCommit(tracker, {
                                      .lastGpuProgress = GpuProgressValue{5},
                                      .wsiMode = WsiRetirementMode::SharedPresentQueueDrain,
                                  });
    ASSERT_TRUE(id.IsValid());

    auto poll = tracker.Service(PresentationRetirementMode::PollOnly,
                                {.completedGpuProgress = GpuProgressValue{5}});
    ASSERT_TRUE(poll.IsOk()) << poll.GetError().Message();
    EXPECT_TRUE(poll.Unwrap().readyForDestruction.empty());
    EXPECT_TRUE(poll.Unwrap().presentQueueDrainRequired);

    auto hiddenDrain = tracker.Service(PresentationRetirementMode::PollOnly,
                                       {.sharedPresentQueueDrainCompleted = true});
    ASSERT_TRUE(hiddenDrain.IsErr());
    EXPECT_EQ(hiddenDrain.GetError().Code(), ErrorCode::InvalidData);
}

TEST(PresentationResourceRetirement, SharedQueueDrainCompletesOnlyGpuReadyResources) {
    auto tracker = MakeTracker(3);
    const PresentationRetirementId first =
        ReserveAndCommit(tracker, {
                                      .lastGpuProgress = GpuProgressValue{3},
                                      .wsiMode = WsiRetirementMode::SharedPresentQueueDrain,
                                  });
    const PresentationRetirementId second =
        ReserveAndCommit(tracker, {
                                      .lastGpuProgress = GpuProgressValue{8},
                                      .wsiMode = WsiRetirementMode::SharedPresentQueueDrain,
                                  });

    auto drained = tracker.Service(
        PresentationRetirementMode::AllowPresentQueueDrain,
        {.completedGpuProgress = GpuProgressValue{3}, .sharedPresentQueueDrainCompleted = true});
    ASSERT_TRUE(drained.IsOk()) << drained.GetError().Message();
    ASSERT_EQ(drained.Unwrap().readyForDestruction.size(), 1U);
    EXPECT_EQ(drained.Unwrap().readyForDestruction[0], first);
    EXPECT_FALSE(drained.Unwrap().presentQueueDrainRequired);

    ASSERT_TRUE(tracker.AcknowledgeDestruction(first).IsOk());
    auto secondGpu = tracker.Service(PresentationRetirementMode::PollOnly,
                                     {.completedGpuProgress = GpuProgressValue{8}});
    ASSERT_TRUE(secondGpu.IsOk()) << secondGpu.GetError().Message();
    ASSERT_EQ(secondGpu.Unwrap().readyForDestruction.size(), 1U);
    EXPECT_EQ(secondGpu.Unwrap().readyForDestruction[0], second);
}

TEST(PresentationResourceRetirement, InvalidEvidenceIsTransactionalAndIdentityChecked) {
    auto tracker = MakeTracker(3);
    const PresentationRetirementId first =
        ReserveAndCommit(tracker, {
                                      .lastGpuProgress = GpuProgressValue{4},
                                      .wsiMode = WsiRetirementMode::PollableCompletion,
                                      .wsiCompletionIdentity = 100,
                                  });
    const PresentationRetirementId second =
        ReserveAndCommit(tracker, {
                                      .lastGpuProgress = GpuProgressValue{4},
                                      .wsiMode = WsiRetirementMode::PollableCompletion,
                                      .wsiCompletionIdentity = 200,
                                  });

    const std::array invalidEvidence{
        PresentCompletionEvidence{.id = first, .completionIdentity = 100},
        PresentCompletionEvidence{.id = second, .completionIdentity = 201},
    };
    auto invalid = tracker.Service(PresentationRetirementMode::PollOnly,
                                   {.completedGpuProgress = GpuProgressValue{4},
                                    .completedPollablePresentations = std::span{invalidEvidence}});
    ASSERT_TRUE(invalid.IsErr());
    EXPECT_EQ(invalid.GetError().Code(), ErrorCode::InvalidData);

    const std::array firstOnly{PresentCompletionEvidence{
        .id = first,
        .completionIdentity = 100,
    }};
    auto noPartialGpuUpdate =
        tracker.Service(PresentationRetirementMode::PollOnly,
                        {.completedPollablePresentations = std::span{firstOnly}});
    ASSERT_TRUE(noPartialGpuUpdate.IsOk()) << noPartialGpuUpdate.GetError().Message();
    EXPECT_TRUE(noPartialGpuUpdate.Unwrap().readyForDestruction.empty());

    auto completeFirst = tracker.Service(PresentationRetirementMode::PollOnly,
                                         {.completedGpuProgress = GpuProgressValue{4}});
    ASSERT_TRUE(completeFirst.IsOk()) << completeFirst.GetError().Message();
    ASSERT_EQ(completeFirst.Unwrap().readyForDestruction.size(), 1U);
    EXPECT_EQ(completeFirst.Unwrap().readyForDestruction[0], first);
}

TEST(PresentationResourceRetirement, RejectsPrematureOrStaleDestructionAndProgressRegression) {
    auto tracker = MakeTracker(2);
    const PresentationRetirementId id =
        ReserveAndCommit(tracker, {.lastGpuProgress = GpuProgressValue{12}});

    auto premature = tracker.AcknowledgeDestruction(id);
    ASSERT_TRUE(premature.IsErr());
    EXPECT_EQ(premature.GetError().Code(), ErrorCode::InvalidState);

    ASSERT_TRUE(tracker
                    .Service(PresentationRetirementMode::PollOnly,
                             {.completedGpuProgress = GpuProgressValue{12}})
                    .IsOk());
    auto regression = tracker.Service(PresentationRetirementMode::PollOnly,
                                      {.completedGpuProgress = GpuProgressValue{11}});
    ASSERT_TRUE(regression.IsErr());
    EXPECT_EQ(regression.GetError().Code(), ErrorCode::InvalidData);

    ASSERT_TRUE(tracker.AcknowledgeDestruction(id).IsOk());
    auto stale = tracker.AcknowledgeDestruction(id);
    ASSERT_TRUE(stale.IsErr());
    EXPECT_EQ(stale.GetError().Code(), ErrorCode::InvalidData);

    auto unnecessaryDrain = tracker.Service(PresentationRetirementMode::AllowPresentQueueDrain,
                                            {.sharedPresentQueueDrainCompleted = true});
    ASSERT_TRUE(unnecessaryDrain.IsErr());
    EXPECT_EQ(unnecessaryDrain.GetError().Code(), ErrorCode::InvalidState);
}

static_assert(std::is_trivially_copyable_v<PresentCompletionEvidence>);
static_assert(std::is_trivially_copyable_v<PresentationRetirementId>);

} // namespace
