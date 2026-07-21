#include "engine/platform/sdl3/window_registry_sdl3_internal.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <optional>

namespace {

using duct::platform::WindowId;
using duct::platform::detail::SdlWindowEventLookupStatus;
using duct::platform::detail::SdlWindowGenerationDomain;
using duct::platform::detail::SdlWindowRegistry;
using duct::platform::detail::SdlWindowRegistryTestAccess;

[[nodiscard]] auto FakeWindow(std::uintptr_t value) noexcept -> SDL_Window* {
    return reinterpret_cast<SDL_Window*>(value);
}

} // namespace

TEST(SdlWindowRegistry, RegisterCreatesLiveGenerationOneIdentity) {
    SdlWindowRegistry registry;

    auto registered = registry.Register(FakeWindow(1), 41U, 1'000U);

    ASSERT_TRUE(registered.IsOk()) << registered.GetError().Message();
    const WindowId id = registered.Unwrap();
    EXPECT_EQ(id, (WindowId{.index = 0, .generation = 1}));
    EXPECT_EQ(registry.GetLiveCount(), 1U);
    EXPECT_EQ(registry.GetLeaseCount(), 1U);
    EXPECT_EQ(registry.GetSlotCount(), 1U);
    EXPECT_TRUE(registry.MatchesLive(id, FakeWindow(1)));
    EXPECT_FALSE(registry.MatchesLive(id, FakeWindow(2)));

    auto resolved = registry.ResolveLive(id);
    ASSERT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
    EXPECT_EQ(resolved.Unwrap().get().window, FakeWindow(1));
    EXPECT_EQ(resolved.Unwrap().get().sdlId, 41U);
    EXPECT_EQ(resolved.Unwrap().get().creationTimestampNs, 1'000U);
    auto reverseResolved = registry.ResolveLiveWindow(FakeWindow(1));
    ASSERT_TRUE(reverseResolved.IsOk()) << reverseResolved.GetError().Message();
    EXPECT_EQ(reverseResolved.Unwrap(), id);
    EXPECT_TRUE(registry.ResolveLiveWindow(nullptr).IsErr());
    EXPECT_TRUE(registry.ResolveLiveWindow(FakeWindow(2)).IsErr());
}

TEST(SdlWindowRegistry, RejectsInvalidAndDuplicateNativeIdentity) {
    SdlWindowRegistry registry;

    EXPECT_TRUE(registry.Register(nullptr, 1U, 10U).IsErr());
    EXPECT_TRUE(registry.Register(FakeWindow(1), 0U, 10U).IsErr());

    auto first = registry.Register(FakeWindow(1), 7U, 10U);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();

    EXPECT_TRUE(registry.Register(FakeWindow(2), 7U, 20U).IsErr());
    EXPECT_TRUE(registry.Register(FakeWindow(1), 8U, 20U).IsErr());
    EXPECT_EQ(registry.GetLiveCount(), 1U);
}

TEST(SdlWindowRegistry, ReleaseReusesSlotWithNewGenerationAndRejectsStaleId) {
    SdlWindowRegistry registry;
    auto firstResult = registry.Register(FakeWindow(1), 7U, 10U);
    ASSERT_TRUE(firstResult.IsOk()) << firstResult.GetError().Message();
    const WindowId first = firstResult.Unwrap();

    ASSERT_TRUE(registry.Release(first, 20U).IsOk());
    EXPECT_TRUE(registry.ResolveLive(first).IsErr());

    auto secondResult = registry.Register(FakeWindow(2), 8U, 30U);
    ASSERT_TRUE(secondResult.IsOk()) << secondResult.GetError().Message();
    const WindowId second = secondResult.Unwrap();
    EXPECT_EQ(second.index, first.index);
    EXPECT_EQ(second.generation, first.generation + 1U);
    EXPECT_TRUE(registry.ResolveLive(first).IsErr());
    EXPECT_TRUE(registry.ResolveLive(second).IsOk());
}

TEST(SdlWindowRegistry, SharedGenerationDomainPreventsCrossRegistryLifetimeAliasing) {
    SdlWindowGenerationDomain domain;
    WindowId stale{};
    {
        SdlWindowRegistry firstRegistry(&domain);
        stale = firstRegistry.Register(FakeWindow(1), 7U, 10U).Unwrap();
    }

    SdlWindowRegistry secondRegistry(&domain);
    const WindowId current = secondRegistry.Register(FakeWindow(2), 8U, 20U).Unwrap();

    EXPECT_EQ(current.index, stale.index);
    EXPECT_NE(current.generation, stale.generation);
    EXPECT_TRUE(secondRegistry.ResolveLive(stale).IsErr());
    EXPECT_TRUE(secondRegistry.ResolveLive(current).IsOk());
}

TEST(SdlWindowRegistry, BeginRetirementQuarantinesEventsBeforeNativeRelease) {
    SdlWindowRegistry registry;
    const WindowId id = registry.Register(FakeWindow(1), 7U, 10U).Unwrap();

    ASSERT_TRUE(registry.BeginRetirement(id, 20U).IsOk());
    EXPECT_TRUE(registry.ResolveLive(id).IsErr());
    EXPECT_TRUE(registry.Resolve(id).IsOk());
    EXPECT_EQ(registry.GetLiveCount(), 0U);
    EXPECT_EQ(registry.GetLeaseCount(), 1U);
    EXPECT_TRUE(registry.MatchesLease(id, FakeWindow(1)));
    EXPECT_FALSE(registry.MatchesLive(id, FakeWindow(1)));
    auto lookup = registry.ClassifyEvent(7U, 21U);
    ASSERT_TRUE(lookup.IsOk()) << lookup.GetError().Message();
    EXPECT_EQ(lookup.Unwrap().status, SdlWindowEventLookupStatus::Retired);

    ASSERT_TRUE(registry.Release(id, 30U).IsOk());
    EXPECT_TRUE(registry.Resolve(id).IsErr());
    EXPECT_FALSE(registry.MatchesLease(id, FakeWindow(1)));
    EXPECT_EQ(registry.GetLeaseCount(), 0U);
}

TEST(SdlWindowRegistry, ParentGraphRejectsSelfCycleStaleAndNoOpChanges) {
    SdlWindowRegistry registry;
    const WindowId root = registry.Register(FakeWindow(1), 7U, 10U).Unwrap();
    const WindowId alternate = registry.Register(FakeWindow(2), 8U, 11U).Unwrap();
    const WindowId child =
        registry.Register(FakeWindow(3), 9U, 12U, std::optional<WindowId>{root}).Unwrap();
    const WindowId grandchild =
        registry.Register(FakeWindow(4), 10U, 13U, std::optional<WindowId>{child}).Unwrap();
    const WindowId sibling =
        registry.Register(FakeWindow(5), 11U, 14U, std::optional<WindowId>{root}).Unwrap();

    auto childRecord = registry.ResolveLive(child);
    ASSERT_TRUE(childRecord.IsOk()) << childRecord.GetError().Message();
    EXPECT_EQ(childRecord.Unwrap().get().parent, std::optional<WindowId>{root});

    EXPECT_TRUE(registry.PrepareParentChange(child, std::optional<WindowId>{child}).IsErr());
    EXPECT_TRUE(registry.PrepareParentChange(root, std::optional<WindowId>{grandchild}).IsErr());
    EXPECT_TRUE(registry.PrepareParentChange(child, std::optional<WindowId>{root}).IsErr());
    EXPECT_TRUE(registry.PrepareParentChange(child, std::optional<WindowId>{sibling}).IsErr());

    const WindowId stale{.index = 99U, .generation = 1U};
    EXPECT_TRUE(registry.PrepareParentChange(child, std::optional<WindowId>{stale}).IsErr());
    EXPECT_TRUE(registry.Register(FakeWindow(6), 12U, 15U, stale).IsErr());

    auto reparent = registry.PrepareParentChange(child, std::optional<WindowId>{alternate});
    ASSERT_TRUE(reparent.IsOk()) << reparent.GetError().Message();
    EXPECT_TRUE(registry.CommitParentChange(reparent.Unwrap()));
    childRecord = registry.ResolveLive(child);
    ASSERT_TRUE(childRecord.IsOk()) << childRecord.GetError().Message();
    EXPECT_EQ(childRecord.Unwrap().get().parent, std::optional<WindowId>{alternate});

    auto unparent = registry.PrepareParentChange(child, std::nullopt);
    ASSERT_TRUE(unparent.IsOk()) << unparent.GetError().Message();
    EXPECT_TRUE(registry.CommitParentChange(unparent.Unwrap()));
    EXPECT_FALSE(registry.ResolveLive(child).Unwrap().get().parent.has_value());
}

TEST(SdlWindowRegistry, ParentRetirementRequiresChildrenToRetireFirst) {
    SdlWindowRegistry registry;
    const WindowId root = registry.Register(FakeWindow(1), 7U, 10U).Unwrap();
    const WindowId child =
        registry.Register(FakeWindow(2), 8U, 11U, std::optional<WindowId>{root}).Unwrap();
    const WindowId grandchild =
        registry.Register(FakeWindow(3), 9U, 12U, std::optional<WindowId>{child}).Unwrap();

    auto rootRetirement = registry.BeginRetirement(root, 20U);
    ASSERT_TRUE(rootRetirement.IsErr());
    EXPECT_EQ(rootRetirement.GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_TRUE(registry.ResolveLive(root).IsOk());

    ASSERT_TRUE(registry.BeginRetirement(grandchild, 21U).IsOk());
    ASSERT_TRUE(registry.BeginRetirement(child, 22U).IsOk());
    ASSERT_TRUE(registry.BeginRetirement(root, 23U).IsOk());

    EXPECT_TRUE(registry.Release(root, 24U).IsErr());
    ASSERT_TRUE(registry.Release(grandchild, 25U).IsOk());
    ASSERT_TRUE(registry.Release(child, 26U).IsOk());
    ASSERT_TRUE(registry.Release(root, 27U).IsOk());
    EXPECT_EQ(registry.GetLeaseCount(), 0U);
}

TEST(SdlWindowRegistry, EventTimestampCannotCrossAReusedSdlIdentity) {
    SdlWindowRegistry registry;
    const WindowId oldId = registry.Register(FakeWindow(1), 7U, 100U).Unwrap();
    ASSERT_TRUE(registry.Release(oldId, 200U).IsOk());

    const WindowId newId = registry.Register(FakeWindow(2), 7U, 300U).Unwrap();
    auto staleResult = registry.ClassifyEvent(7U, 150U);
    auto ambiguousResult = registry.ClassifyEvent(7U, 0U);
    auto currentResult = registry.ClassifyEvent(7U, 301U);
    ASSERT_TRUE(staleResult.IsOk()) << staleResult.GetError().Message();
    ASSERT_TRUE(ambiguousResult.IsOk()) << ambiguousResult.GetError().Message();
    ASSERT_TRUE(currentResult.IsOk()) << currentResult.GetError().Message();
    const auto stale = staleResult.Unwrap();
    const auto ambiguous = ambiguousResult.Unwrap();
    const auto current = currentResult.Unwrap();

    EXPECT_EQ(stale.status, SdlWindowEventLookupStatus::PredatesLiveWindow);
    EXPECT_FALSE(stale.windowId.IsValid());
    EXPECT_EQ(ambiguous.status, SdlWindowEventLookupStatus::AmbiguousAfterReuse);
    EXPECT_FALSE(ambiguous.windowId.IsValid());
    EXPECT_EQ(current.status, SdlWindowEventLookupStatus::Live);
    EXPECT_EQ(current.windowId, newId);
}

TEST(SdlWindowRegistry, TombstoneSurvivesUntilTheNextSuccessfulPollCompletes) {
    SdlWindowRegistry registry;
    const WindowId id = registry.Register(FakeWindow(1), 7U, 100U).Unwrap();
    ASSERT_TRUE(registry.Release(id, 200U).IsOk());

    EXPECT_EQ(registry.GetTombstoneCount(), 1U);
    auto retiredLookup = registry.ClassifyEvent(7U, 201U);
    ASSERT_TRUE(retiredLookup.IsOk()) << retiredLookup.GetError().Message();
    EXPECT_EQ(retiredLookup.Unwrap().status, SdlWindowEventLookupStatus::Retired);

    ASSERT_TRUE(registry.CompleteSuccessfulPoll().IsOk());
    EXPECT_EQ(registry.GetTombstoneCount(), 0U);
    auto unknownLookup = registry.ClassifyEvent(7U, 201U);
    ASSERT_TRUE(unknownLookup.IsOk()) << unknownLookup.GetError().Message();
    EXPECT_EQ(unknownLookup.Unwrap().status, SdlWindowEventLookupStatus::Unknown);
}

TEST(SdlWindowRegistry, GenerationExhaustionPermanentlyRetiresReleasedSlot) {
    SdlWindowRegistry registry;
    const WindowId initial = registry.Register(FakeWindow(1), 7U, 100U).Unwrap();
    auto exhaustedResult = SdlWindowRegistryTestAccess::SetGeneration(
        registry, initial, std::numeric_limits<std::uint32_t>::max());
    ASSERT_TRUE(exhaustedResult.IsOk()) << exhaustedResult.GetError().Message();
    const WindowId exhausted = exhaustedResult.Unwrap();

    ASSERT_TRUE(registry.Release(exhausted, 200U).IsOk());
    EXPECT_EQ(registry.GetLiveCount(), 0U);
    EXPECT_EQ(registry.GetPermanentlyRetiredSlotCount(), 1U);

    auto replacementResult = registry.Register(FakeWindow(2), 8U, 300U);
    ASSERT_TRUE(replacementResult.IsOk()) << replacementResult.GetError().Message();
    EXPECT_NE(replacementResult.Unwrap().index, exhausted.index);
    EXPECT_TRUE(registry.Resolve(exhausted).IsErr());
}

TEST(SdlWindowRegistry, InvalidAndStaleOperationsReturnExplicitErrors) {
    SdlWindowRegistry registry;
    const WindowId invalid{};
    const WindowId outOfRange{.index = 9U, .generation = 1U};

    EXPECT_TRUE(registry.Resolve(invalid).IsErr());
    EXPECT_TRUE(registry.ResolveLive(outOfRange).IsErr());
    EXPECT_TRUE(registry.BeginRetirement(invalid, 10U).IsErr());
    EXPECT_TRUE(registry.Release(outOfRange, 10U).IsErr());
}
