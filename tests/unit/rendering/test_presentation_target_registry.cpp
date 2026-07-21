#include "engine/rendering/rhi/presentation_target_registry_internal.h"

#include <gtest/gtest.h>

#include <limits>
#include <string_view>
#include <type_traits>
#include <utility>

namespace {

using duct::ErrorCode;
using duct::platform::WindowId;
using duct::rhi::detail::BackendPresentationTargetHandle;
using duct::rhi::detail::BackendPresentationTargetPacingRole;
using duct::rhi::detail::BackendPresentationTargetRegistry;
using duct::rhi::detail::BackendPresentationTargetRegistryState;
using duct::rhi::detail::BackendPresentationTargetRegistryTestAccess;
using duct::rhi::detail::BackendPresentationTargetRetirementKey;

constexpr auto MakeWindowId(std::uint32_t index) noexcept -> WindowId {
    return WindowId{.index = index, .generation = 1};
}

auto CommitPrimary(BackendPresentationTargetRegistry& registry, WindowId windowId)
    -> BackendPresentationTargetHandle {
    auto reserved = registry.ReserveCreation(
        windowId, BackendPresentationTargetPacingRole::PrimaryFramePacer, "primary");
    EXPECT_TRUE(reserved.IsOk()) << reserved.GetError().Message();
    const BackendPresentationTargetHandle handle = reserved.Unwrap();
    auto committed = registry.CommitCreation(handle);
    EXPECT_TRUE(committed.IsOk()) << committed.GetError().Message();
    return handle;
}

auto CommitFollower(BackendPresentationTargetRegistry& registry, WindowId windowId,
                    std::string debugName = "follower") -> BackendPresentationTargetHandle {
    auto reserved = registry.ReserveCreation(
        windowId, BackendPresentationTargetPacingRole::Follower, std::move(debugName));
    EXPECT_TRUE(reserved.IsOk()) << reserved.GetError().Message();
    const BackendPresentationTargetHandle handle = reserved.Unwrap();
    auto committed = registry.CommitCreation(handle);
    EXPECT_TRUE(committed.IsOk()) << committed.GetError().Message();
    return handle;
}

auto RetireAndComplete(BackendPresentationTargetRegistry& registry,
                       BackendPresentationTargetHandle handle) -> void {
    auto retirement = registry.BeginRetirement(handle);
    ASSERT_TRUE(retirement.IsOk()) << retirement.GetError().Message();
    auto completed = registry.CompleteRetirement(retirement.Unwrap());
    ASSERT_TRUE(completed.IsOk()) << completed.GetError().Message();
}

TEST(PresentationTargetRegistry, RejectsInvalidWindowAndFollowerBeforePrimary) {
    BackendPresentationTargetRegistry registry;

    auto invalid = registry.ReserveCreation(
        WindowId{}, BackendPresentationTargetPacingRole::PrimaryFramePacer, "invalid");
    ASSERT_TRUE(invalid.IsErr());
    EXPECT_EQ(invalid.GetError().Code(), ErrorCode::InvalidData);

    auto follower = registry.ReserveCreation(
        MakeWindowId(2), BackendPresentationTargetPacingRole::Follower, "orphan");
    ASSERT_TRUE(follower.IsErr());
    EXPECT_EQ(follower.GetError().Code(), ErrorCode::InvalidState);
    EXPECT_NE(follower.GetError().Message().find("live primary"), std::string_view::npos);

    auto unknownRole = registry.ReserveCreation(
        MakeWindowId(3), static_cast<BackendPresentationTargetPacingRole>(0xFF), "unknown-role");
    ASSERT_TRUE(unknownRole.IsErr());
    EXPECT_EQ(unknownRole.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(registry.TargetCount(), 0U);
}

TEST(PresentationTargetRegistry, TwoPhaseCommitEnforcesWindowAndPrimaryUniqueness) {
    BackendPresentationTargetRegistry registry;
    const WindowId primaryWindow = MakeWindowId(1);

    auto reserved = registry.ReserveCreation(
        primaryWindow, BackendPresentationTargetPacingRole::PrimaryFramePacer, "primary");
    ASSERT_TRUE(reserved.IsOk()) << reserved.GetError().Message();
    const BackendPresentationTargetHandle primary = reserved.Unwrap();

    auto creating = registry.Resolve(primary, "inspect creating target");
    ASSERT_TRUE(creating.IsOk()) << creating.GetError().Message();
    EXPECT_EQ(creating.Unwrap().get().state, BackendPresentationTargetRegistryState::Creating);
    EXPECT_EQ(creating.Unwrap().get().windowId, primaryWindow);
    EXPECT_EQ(creating.Unwrap().get().debugName, "primary");
    EXPECT_FALSE(registry.HasLivePrimary());

    auto prematureFollower = registry.ReserveCreation(
        MakeWindowId(2), BackendPresentationTargetPacingRole::Follower, "follower");
    ASSERT_TRUE(prematureFollower.IsErr());
    EXPECT_EQ(prematureFollower.GetError().Code(), ErrorCode::InvalidState);

    auto duplicateWindow = registry.ReserveCreation(
        primaryWindow, BackendPresentationTargetPacingRole::Follower, "duplicate-window");
    ASSERT_TRUE(duplicateWindow.IsErr());
    EXPECT_EQ(duplicateWindow.GetError().Code(), ErrorCode::AlreadyExists);

    auto competingPrimary = registry.ReserveCreation(
        MakeWindowId(3), BackendPresentationTargetPacingRole::PrimaryFramePacer,
        "competing-primary");
    ASSERT_TRUE(competingPrimary.IsErr());
    EXPECT_EQ(competingPrimary.GetError().Code(), ErrorCode::AlreadyExists);

    auto committed = registry.CommitCreation(primary);
    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    EXPECT_TRUE(registry.HasLivePrimary());
    EXPECT_EQ(registry.LiveTargetCount(), 1U);
}

TEST(PresentationTargetRegistry, CreationRollbackInvalidatesHandleAndPermitsPrimaryRetry) {
    BackendPresentationTargetRegistry registry;
    const WindowId windowId = MakeWindowId(1);

    auto firstResult = registry.ReserveCreation(
        windowId, BackendPresentationTargetPacingRole::PrimaryFramePacer, "first-attempt");
    ASSERT_TRUE(firstResult.IsOk()) << firstResult.GetError().Message();
    const BackendPresentationTargetHandle first = firstResult.Unwrap();

    auto rollback = registry.RollbackCreation(first);
    ASSERT_TRUE(rollback.IsOk()) << rollback.GetError().Message();
    EXPECT_EQ(registry.TargetCount(), 0U);

    auto stale = registry.Resolve(first, "stale creation handle");
    ASSERT_TRUE(stale.IsErr());
    EXPECT_EQ(stale.GetError().Code(), ErrorCode::InvalidData);

    auto retryResult = registry.ReserveCreation(
        windowId, BackendPresentationTargetPacingRole::PrimaryFramePacer, "retry");
    ASSERT_TRUE(retryResult.IsOk()) << retryResult.GetError().Message();
    const BackendPresentationTargetHandle retry = retryResult.Unwrap();
    EXPECT_EQ(retry.index, first.index);
    EXPECT_NE(retry.generation, first.generation);

    ASSERT_TRUE(registry.CommitCreation(retry).IsOk());
    RetireAndComplete(registry, retry);
}

TEST(PresentationTargetRegistry, FollowerIdentityRemainsQuarantinedUntilRetirementCompletes) {
    BackendPresentationTargetRegistry registry;
    const BackendPresentationTargetHandle primary = CommitPrimary(registry, MakeWindowId(1));
    const WindowId followerWindow = MakeWindowId(2);
    const BackendPresentationTargetHandle follower =
        CommitFollower(registry, followerWindow, "tool-window");

    auto retirement = registry.BeginRetirement(follower);
    ASSERT_TRUE(retirement.IsOk()) << retirement.GetError().Message();
    const BackendPresentationTargetRetirementKey key = retirement.Unwrap();

    auto noLongerLive = registry.ResolveLive(follower, "new presentation batch");
    ASSERT_TRUE(noLongerLive.IsErr());
    EXPECT_EQ(noLongerLive.GetError().Code(), ErrorCode::InvalidState);
    EXPECT_NE(noLongerLive.GetError().Message().find("Retiring"), std::string_view::npos);

    auto duplicateWhileRetiring = registry.ReserveCreation(
        followerWindow, BackendPresentationTargetPacingRole::Follower, "replacement-too-early");
    ASSERT_TRUE(duplicateWhileRetiring.IsErr());
    EXPECT_EQ(duplicateWhileRetiring.GetError().Code(), ErrorCode::AlreadyExists);

    auto retiring = registry.ResolveRetiring(key, "retirement service");
    ASSERT_TRUE(retiring.IsOk()) << retiring.GetError().Message();
    EXPECT_EQ(retiring.Unwrap().get().windowId, followerWindow);

    ASSERT_TRUE(registry.CompleteRetirement(key).IsOk());
    auto replacementResult = registry.ReserveCreation(
        followerWindow, BackendPresentationTargetPacingRole::Follower, "replacement");
    ASSERT_TRUE(replacementResult.IsOk()) << replacementResult.GetError().Message();
    const BackendPresentationTargetHandle replacement = replacementResult.Unwrap();
    EXPECT_EQ(replacement.index, follower.index);
    EXPECT_NE(replacement.generation, follower.generation);
    ASSERT_TRUE(registry.CommitCreation(replacement).IsOk());

    RetireAndComplete(registry, replacement);
    RetireAndComplete(registry, primary);
}

TEST(PresentationTargetRegistry, PrimaryRetiresOnlyAfterEveryFollowerFullyRetires) {
    BackendPresentationTargetRegistry registry;
    const BackendPresentationTargetHandle primary = CommitPrimary(registry, MakeWindowId(1));
    const BackendPresentationTargetHandle first = CommitFollower(registry, MakeWindowId(2));
    const BackendPresentationTargetHandle second = CommitFollower(registry, MakeWindowId(3));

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
    BackendPresentationTargetRegistry registry;
    const BackendPresentationTargetHandle primary = CommitPrimary(registry, MakeWindowId(1));
    RetireAndComplete(registry, primary);

    auto replacementPrimary = registry.ReserveCreation(
        MakeWindowId(2), BackendPresentationTargetPacingRole::PrimaryFramePacer,
        "replacement-primary");
    ASSERT_TRUE(replacementPrimary.IsErr());
    EXPECT_EQ(replacementPrimary.GetError().Code(), ErrorCode::AlreadyExists);

    auto orphanFollower = registry.ReserveCreation(
        MakeWindowId(3), BackendPresentationTargetPacingRole::Follower, "orphan-follower");
    ASSERT_TRUE(orphanFollower.IsErr());
    EXPECT_EQ(orphanFollower.GetError().Code(), ErrorCode::InvalidState);
    EXPECT_TRUE(registry.ValidateEmpty("post-primary shutdown").IsOk());
}

TEST(PresentationTargetRegistry, RetirementKeysRejectMismatchAndStaleReuse) {
    BackendPresentationTargetRegistry registry;
    const BackendPresentationTargetHandle primary = CommitPrimary(registry, MakeWindowId(1));
    const BackendPresentationTargetHandle follower = CommitFollower(registry, MakeWindowId(2));

    auto retirement = registry.BeginRetirement(follower);
    ASSERT_TRUE(retirement.IsOk()) << retirement.GetError().Message();
    const BackendPresentationTargetRetirementKey key = retirement.Unwrap();
    const BackendPresentationTargetRetirementKey wrongSerial{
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
    BackendPresentationTargetRegistry registry;
    const BackendPresentationTargetHandle primary = CommitPrimary(registry, MakeWindowId(1));
    const WindowId followerWindow = MakeWindowId(2);

    auto reserved = registry.ReserveCreation(
        followerWindow, BackendPresentationTargetPacingRole::Follower, "max-generation");
    ASSERT_TRUE(reserved.IsOk()) << reserved.GetError().Message();
    auto maxGeneration = BackendPresentationTargetRegistryTestAccess::SetGeneration(
        registry, reserved.Unwrap(), std::numeric_limits<std::uint32_t>::max());
    ASSERT_TRUE(maxGeneration.IsOk()) << maxGeneration.GetError().Message();
    const BackendPresentationTargetHandle exhausted = maxGeneration.Unwrap();

    ASSERT_TRUE(registry.RollbackCreation(exhausted).IsOk());
    auto replacement = registry.ReserveCreation(
        followerWindow, BackendPresentationTargetPacingRole::Follower, "new-slot");
    ASSERT_TRUE(replacement.IsOk()) << replacement.GetError().Message();
    EXPECT_NE(replacement.Unwrap().index, exhausted.index);
    EXPECT_NE(replacement.Unwrap().generation, 0U);
    ASSERT_TRUE(registry.CommitCreation(replacement.Unwrap()).IsOk());

    RetireAndComplete(registry, replacement.Unwrap());
    RetireAndComplete(registry, primary);
}

TEST(PresentationTargetRegistry, EmptyValidationReportsOutstandingLifecycleState) {
    BackendPresentationTargetRegistry registry;
    EXPECT_TRUE(registry.ValidateEmpty("initial").IsOk());

    const BackendPresentationTargetHandle primary = CommitPrimary(registry, MakeWindowId(1));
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

static_assert(std::is_trivially_copyable_v<BackendPresentationTargetHandle>);
static_assert(std::is_standard_layout_v<BackendPresentationTargetHandle>);
static_assert(std::is_trivially_copyable_v<BackendPresentationTargetRetirementKey>);

} // namespace
