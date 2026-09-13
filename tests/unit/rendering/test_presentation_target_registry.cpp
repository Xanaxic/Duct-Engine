#include "engine/rendering/rhi/presentation_target_registry_internal.h"

#include <gtest/gtest.h>

#include <limits>
#include <string_view>
#include <type_traits>
#include <utility>

namespace {

using duct::ErrorCode;
using duct::platform::WindowId;
using duct::rhi::detail::PresentationTargetPacingRole;
using duct::rhi::detail::PresentationTargetRegistry;
using duct::rhi::detail::PresentationTargetRegistryHandle;
using duct::rhi::detail::PresentationTargetRegistryState;
using duct::rhi::detail::PresentationTargetRegistryTestAccess;
using duct::rhi::detail::PresentationTargetRetirementKey;

constexpr auto MakeWindowId(std::uint32_t index) noexcept -> WindowId {
    return WindowId{.index = index, .generation = 1};
}

auto CommitPrimary(PresentationTargetRegistry& registry, WindowId windowId)
    -> PresentationTargetRegistryHandle {
    auto reserved = registry.ReserveCreation(
        windowId, PresentationTargetPacingRole::PrimaryFramePacer, "primary");
    EXPECT_TRUE(reserved.IsOk()) << reserved.GetError().Message();
    const PresentationTargetRegistryHandle handle = reserved.Unwrap();
    auto committed = registry.CommitCreation(handle);
    EXPECT_TRUE(committed.IsOk()) << committed.GetError().Message();
    return handle;
}

auto CommitFollower(PresentationTargetRegistry& registry, WindowId windowId,
                    std::string debugName = "follower") -> PresentationTargetRegistryHandle {
    auto reserved = registry.ReserveCreation(windowId, PresentationTargetPacingRole::Follower,
                                             std::move(debugName));
    EXPECT_TRUE(reserved.IsOk()) << reserved.GetError().Message();
    const PresentationTargetRegistryHandle handle = reserved.Unwrap();
    auto committed = registry.CommitCreation(handle);
    EXPECT_TRUE(committed.IsOk()) << committed.GetError().Message();
    return handle;
}

void RetireAndComplete(PresentationTargetRegistry& registry,
                       PresentationTargetRegistryHandle handle) {
    auto retirement = registry.BeginRetirement(handle);
    ASSERT_TRUE(retirement.IsOk()) << retirement.GetError().Message();
    auto completed = registry.CompleteRetirement(retirement.Unwrap());
    ASSERT_TRUE(completed.IsOk()) << completed.GetError().Message();
}

TEST(PresentationTargetRegistry, RejectsInvalidWindowAndFollowerBeforePrimary) {
    PresentationTargetRegistry registry;

    auto invalid = registry.ReserveCreation(
        WindowId{}, PresentationTargetPacingRole::PrimaryFramePacer, "invalid");
    ASSERT_TRUE(invalid.IsErr());
    EXPECT_EQ(invalid.GetError().Code(), ErrorCode::InvalidData);

    auto follower =
        registry.ReserveCreation(MakeWindowId(2), PresentationTargetPacingRole::Follower, "orphan");
    ASSERT_TRUE(follower.IsErr());
    EXPECT_EQ(follower.GetError().Code(), ErrorCode::InvalidState);
    EXPECT_NE(follower.GetError().Message().find("live primary"), std::string_view::npos);

    auto unknownRole = registry.ReserveCreation(
        MakeWindowId(3), static_cast<PresentationTargetPacingRole>(0xFF), "unknown-role");
    ASSERT_TRUE(unknownRole.IsErr());
    EXPECT_EQ(unknownRole.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(registry.TargetCount(), 0U);
}

TEST(PresentationTargetRegistry, TwoPhaseCommitEnforcesWindowAndPrimaryUniqueness) {
    PresentationTargetRegistry registry;
    const WindowId primaryWindow = MakeWindowId(1);

    auto reserved = registry.ReserveCreation(
        primaryWindow, PresentationTargetPacingRole::PrimaryFramePacer, "primary");
    ASSERT_TRUE(reserved.IsOk()) << reserved.GetError().Message();
    const PresentationTargetRegistryHandle primary = reserved.Unwrap();

    auto creating = registry.Resolve(primary, "inspect creating target");
    ASSERT_TRUE(creating.IsOk()) << creating.GetError().Message();
    EXPECT_EQ(creating.Unwrap().get().state, PresentationTargetRegistryState::Creating);
    EXPECT_EQ(creating.Unwrap().get().windowId, primaryWindow);
    EXPECT_EQ(creating.Unwrap().get().debugName, "primary");
    EXPECT_FALSE(registry.HasLivePrimary());

    auto prematureFollower = registry.ReserveCreation(
        MakeWindowId(2), PresentationTargetPacingRole::Follower, "follower");
    ASSERT_TRUE(prematureFollower.IsErr());
    EXPECT_EQ(prematureFollower.GetError().Code(), ErrorCode::InvalidState);

    auto duplicateWindow = registry.ReserveCreation(
        primaryWindow, PresentationTargetPacingRole::Follower, "duplicate-window");
    ASSERT_TRUE(duplicateWindow.IsErr());
    EXPECT_EQ(duplicateWindow.GetError().Code(), ErrorCode::AlreadyExists);

    auto competingPrimary = registry.ReserveCreation(
        MakeWindowId(3), PresentationTargetPacingRole::PrimaryFramePacer, "competing-primary");
    ASSERT_TRUE(competingPrimary.IsErr());
    EXPECT_EQ(competingPrimary.GetError().Code(), ErrorCode::AlreadyExists);

    auto committed = registry.CommitCreation(primary);
    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    EXPECT_TRUE(registry.HasLivePrimary());
    EXPECT_EQ(registry.LiveTargetCount(), 1U);
}

TEST(PresentationTargetRegistry, CreationRollbackInvalidatesHandleAndPermitsPrimaryRetry) {
    PresentationTargetRegistry registry;
    const WindowId windowId = MakeWindowId(1);

    auto firstResult = registry.ReserveCreation(
        windowId, PresentationTargetPacingRole::PrimaryFramePacer, "first-attempt");
    ASSERT_TRUE(firstResult.IsOk()) << firstResult.GetError().Message();
    const PresentationTargetRegistryHandle first = firstResult.Unwrap();

    auto rollback = registry.RollbackCreation(first);
    ASSERT_TRUE(rollback.IsOk()) << rollback.GetError().Message();
    EXPECT_EQ(registry.TargetCount(), 0U);

    auto stale = registry.Resolve(first, "stale creation handle");
    ASSERT_TRUE(stale.IsErr());
    EXPECT_EQ(stale.GetError().Code(), ErrorCode::InvalidData);

    auto retryResult = registry.ReserveCreation(
        windowId, PresentationTargetPacingRole::PrimaryFramePacer, "retry");
    ASSERT_TRUE(retryResult.IsOk()) << retryResult.GetError().Message();
    const PresentationTargetRegistryHandle retry = retryResult.Unwrap();
    EXPECT_EQ(retry.index, first.index);
    EXPECT_NE(retry.generation, first.generation);

    ASSERT_TRUE(registry.CommitCreation(retry).IsOk());
    RetireAndComplete(registry, retry);
}

TEST(PresentationTargetRegistry, FollowerIdentityRemainsQuarantinedUntilRetirementCompletes) {
    PresentationTargetRegistry registry;
    const PresentationTargetRegistryHandle primary = CommitPrimary(registry, MakeWindowId(1));
    const WindowId followerWindow = MakeWindowId(2);
    const PresentationTargetRegistryHandle follower =
        CommitFollower(registry, followerWindow, "tool-window");

    auto retirement = registry.BeginRetirement(follower);
    ASSERT_TRUE(retirement.IsOk()) << retirement.GetError().Message();
    const PresentationTargetRetirementKey key = retirement.Unwrap();

    auto noLongerLive = registry.ResolveLive(follower, "new presentation batch");
    ASSERT_TRUE(noLongerLive.IsErr());
    EXPECT_EQ(noLongerLive.GetError().Code(), ErrorCode::InvalidState);
    EXPECT_NE(noLongerLive.GetError().Message().find("Retiring"), std::string_view::npos);

    auto duplicateWhileRetiring = registry.ReserveCreation(
        followerWindow, PresentationTargetPacingRole::Follower, "replacement-too-early");
    ASSERT_TRUE(duplicateWhileRetiring.IsErr());
    EXPECT_EQ(duplicateWhileRetiring.GetError().Code(), ErrorCode::AlreadyExists);

    auto retiring = registry.ResolveRetiring(key, "retirement service");
    ASSERT_TRUE(retiring.IsOk()) << retiring.GetError().Message();
    EXPECT_EQ(retiring.Unwrap().get().windowId, followerWindow);

    ASSERT_TRUE(registry.CompleteRetirement(key).IsOk());
    auto replacementResult = registry.ReserveCreation(
        followerWindow, PresentationTargetPacingRole::Follower, "replacement");
    ASSERT_TRUE(replacementResult.IsOk()) << replacementResult.GetError().Message();
    const PresentationTargetRegistryHandle replacement = replacementResult.Unwrap();
    EXPECT_EQ(replacement.index, follower.index);
    EXPECT_NE(replacement.generation, follower.generation);
    ASSERT_TRUE(registry.CommitCreation(replacement).IsOk());

    RetireAndComplete(registry, replacement);
    RetireAndComplete(registry, primary);
}

TEST(PresentationTargetRegistry, PrimaryRetiresOnlyAfterEveryFollowerFullyRetires) {
    PresentationTargetRegistry registry;
    const PresentationTargetRegistryHandle primary = CommitPrimary(registry, MakeWindowId(1));
    const PresentationTargetRegistryHandle first = CommitFollower(registry, MakeWindowId(2));
    const PresentationTargetRegistryHandle second = CommitFollower(registry, MakeWindowId(3));

    auto firstRetirement = registry.BeginRetirement(first);
    ASSERT_TRUE(firstRetirement.IsOk()) << firstRetirement.GetError().Message();

    auto blockedByLiveAndRetiringFollowers = registry.BeginRetirement(primary);
    ASSERT_TRUE(blockedByLiveAndRetiringFollowers.IsErr());
    EXPECT_EQ(blockedByLiveAndRetiringFollowers.GetError().Code(), ErrorCode::InvalidState);

    ASSERT_TRUE(registry.CompleteRetirement(firstRetirement.Unwrap()).IsOk());
    auto blockedBySecondFollower = registry.BeginRetirement(primary);
    ASSERT_TRUE(blockedBySecondFollower.IsErr());

    RetireAndComplete(registry, second);
    RetireAndComplete(registry, primary);
    EXPECT_TRUE(registry.ValidateEmpty("device shutdown").IsOk());
}

TEST(PresentationTargetRegistry, CommittedPrimaryCannotBeReplacedDuringDeviceLifetime) {
    PresentationTargetRegistry registry;
    const PresentationTargetRegistryHandle primary = CommitPrimary(registry, MakeWindowId(1));
    RetireAndComplete(registry, primary);

    auto replacementPrimary = registry.ReserveCreation(
        MakeWindowId(2), PresentationTargetPacingRole::PrimaryFramePacer, "replacement-primary");
    ASSERT_TRUE(replacementPrimary.IsErr());
    EXPECT_EQ(replacementPrimary.GetError().Code(), ErrorCode::AlreadyExists);

    auto orphanFollower = registry.ReserveCreation(
        MakeWindowId(3), PresentationTargetPacingRole::Follower, "orphan-follower");
    ASSERT_TRUE(orphanFollower.IsErr());
    EXPECT_EQ(orphanFollower.GetError().Code(), ErrorCode::InvalidState);
    EXPECT_TRUE(registry.ValidateEmpty("post-primary shutdown").IsOk());
}

TEST(PresentationTargetRegistry, RetirementKeysRejectMismatchAndStaleReuse) {
    PresentationTargetRegistry registry;
    const PresentationTargetRegistryHandle primary = CommitPrimary(registry, MakeWindowId(1));
    const PresentationTargetRegistryHandle follower = CommitFollower(registry, MakeWindowId(2));

    auto retirement = registry.BeginRetirement(follower);
    ASSERT_TRUE(retirement.IsOk()) << retirement.GetError().Message();
    const PresentationTargetRetirementKey key = retirement.Unwrap();
    const PresentationTargetRetirementKey wrongSerial{
        .serial = key.serial + 1,
        .index = key.index,
        .generation = key.generation,
    };

    auto mismatch = registry.CompleteRetirement(wrongSerial);
    ASSERT_TRUE(mismatch.IsErr());
    EXPECT_EQ(mismatch.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(mismatch.GetError().Message().find("mismatched"), std::string_view::npos);

    ASSERT_TRUE(registry.CompleteRetirement(key).IsOk());
    auto stale = registry.CompleteRetirement(key);
    ASSERT_TRUE(stale.IsErr());
    EXPECT_EQ(stale.GetError().Code(), ErrorCode::InvalidData);

    RetireAndComplete(registry, primary);
}

TEST(PresentationTargetRegistry, GenerationExhaustionPermanentlyRetiresSlot) {
    PresentationTargetRegistry registry;
    const PresentationTargetRegistryHandle primary = CommitPrimary(registry, MakeWindowId(1));
    const WindowId followerWindow = MakeWindowId(2);

    auto reserved = registry.ReserveCreation(followerWindow, PresentationTargetPacingRole::Follower,
                                             "max-generation");
    ASSERT_TRUE(reserved.IsOk()) << reserved.GetError().Message();
    auto maxGeneration = PresentationTargetRegistryTestAccess::SetGeneration(
        registry, reserved.Unwrap(), std::numeric_limits<std::uint32_t>::max());
    ASSERT_TRUE(maxGeneration.IsOk()) << maxGeneration.GetError().Message();
    const PresentationTargetRegistryHandle exhausted = maxGeneration.Unwrap();

    ASSERT_TRUE(registry.RollbackCreation(exhausted).IsOk());
    auto replacement = registry.ReserveCreation(followerWindow,
                                                PresentationTargetPacingRole::Follower, "new-slot");
    ASSERT_TRUE(replacement.IsOk()) << replacement.GetError().Message();
    EXPECT_NE(replacement.Unwrap().index, exhausted.index);
    EXPECT_NE(replacement.Unwrap().generation, 0U);
    ASSERT_TRUE(registry.CommitCreation(replacement.Unwrap()).IsOk());

    RetireAndComplete(registry, replacement.Unwrap());
    RetireAndComplete(registry, primary);
}

TEST(PresentationTargetRegistry, EmptyValidationReportsOutstandingLifecycleState) {
    PresentationTargetRegistry registry;
    EXPECT_TRUE(registry.ValidateEmpty("initial").IsOk());

    const PresentationTargetRegistryHandle primary = CommitPrimary(registry, MakeWindowId(1));
    auto live = registry.ValidateEmpty("device teardown");
    ASSERT_TRUE(live.IsErr());
    EXPECT_EQ(live.GetError().Code(), ErrorCode::InvalidState);
    EXPECT_NE(live.GetError().Message().find("targets=1"), std::string_view::npos);

    auto retirement = registry.BeginRetirement(primary);
    ASSERT_TRUE(retirement.IsOk()) << retirement.GetError().Message();
    auto retiring = registry.ValidateEmpty("device teardown");
    ASSERT_TRUE(retiring.IsErr());

    ASSERT_TRUE(registry.CompleteRetirement(retirement.Unwrap()).IsOk());
    EXPECT_TRUE(registry.ValidateEmpty("device teardown").IsOk());
}

static_assert(std::is_trivially_copyable_v<PresentationTargetRegistryHandle>);
static_assert(std::is_standard_layout_v<PresentationTargetRegistryHandle>);
static_assert(std::is_trivially_copyable_v<PresentationTargetRetirementKey>);

} // namespace
