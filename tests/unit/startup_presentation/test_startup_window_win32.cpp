#include "engine/platform/startup_presentation/startup_window_internal.h"

#include "startup_window_fixture_win32.h"
#include "startup_window_test_support.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <variant>

namespace {

using duct::Error;
using duct::ErrorCode;
using duct::ErrorSubsystem;
using duct::NativeErrorCode;
using duct::NativeErrorDomain;
using duct::Result;
using duct::startup_presentation::StartupWindow;
using duct::startup_presentation::StartupWindowAvailable;
using duct::startup_presentation::StartupWindowUpdateOutcome;
using duct::startup_presentation::detail::StartupMonitorWorkArea;
using duct::startup_presentation::detail::StartupWindowRevealState;
using duct::startup_presentation::detail::StartupWindowTestAccess;
using duct::startup_presentation::test::FixturePath;
using duct::startup_presentation::test::MakeSnapshot;
using duct::startup_presentation::test::MakeValidSpec;
using duct::startup_presentation::test::StartupWindowWin32Fixture;

static_assert(!std::is_copy_constructible_v<StartupWindow>);
static_assert(!std::is_copy_assignable_v<StartupWindow>);
static_assert(std::is_nothrow_move_constructible_v<StartupWindow>);
static_assert(std::is_nothrow_move_assignable_v<StartupWindow>);

[[nodiscard]] auto NextPollingSnapshot(std::uint64_t sequence) {
    auto snapshot = MakeSnapshot(sequence);
    snapshot.progressNumerator = sequence;
    snapshot.progressDenominator = 1'000;
    return snapshot;
}

[[nodiscard]] auto MakeSyntheticFullHdWorkAreaCenteredOn(
    const duct::startup_presentation::detail::StartupPhysicalLayout& layout)
    -> StartupMonitorWorkArea {
    constexpr std::int64_t kHalfWidth = 960;
    constexpr std::int64_t kHalfHeight = 540;
    const std::int64_t centerX = static_cast<std::int64_t>(layout.windowLeft) +
                                 static_cast<std::int64_t>(layout.clientSize.width / 2U);
    const std::int64_t centerY = static_cast<std::int64_t>(layout.windowTop) +
                                 static_cast<std::int64_t>(layout.clientSize.height / 2U);
    return StartupMonitorWorkArea{.left = static_cast<std::int32_t>(centerX - kHalfWidth),
                                  .top = static_cast<std::int32_t>(centerY - kHalfHeight),
                                  .right = static_cast<std::int32_t>(centerX + kHalfWidth),
                                  .bottom = static_cast<std::int32_t>(centerY + kHalfHeight)};
}

TEST_F(StartupWindowWin32Fixture, ManifestMakesPerMonitorV2CapabilityAvailable) {
    const auto capability = StartupWindow::QueryCapability();
    EXPECT_TRUE(std::holds_alternative<StartupWindowAvailable>(capability));
}

TEST_F(StartupWindowWin32Fixture, InitialCursorMonitorLayoutSelectsACoveringDensityTier) {
    const auto spec = MakeValidSpec();
    auto created = StartupWindowTestAccess::CreateHidden(spec, MakeSnapshot());
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto window = std::move(created).Unwrap();

    auto queried = StartupWindowTestAccess::CurrentPhysicalLayout(window);
    ASSERT_TRUE(queried.IsOk()) << queried.GetError().Message();
    const auto& layout = queried.Unwrap();
    EXPECT_GT(layout.designScaleGridQ, 0U);
    EXPECT_LE(layout.designScaleGridQ, 200U);
    EXPECT_EQ(layout.clientSize.width, layout.designScaleGridQ * 16U);
    EXPECT_EQ(layout.clientSize.height, layout.designScaleGridQ * 9U);
    EXPECT_GE(layout.backgroundScalePercent, layout.designScaleGridQ * 2U);
    const auto selected =
        std::find_if(spec.assets.backgrounds.begin(), spec.assets.backgrounds.end(),
                     [&layout](const auto& variant) {
                         return variant.scalePercent == layout.backgroundScalePercent;
                     });
    ASSERT_NE(selected, spec.assets.backgrounds.end());
    EXPECT_GE(selected->expectedPixels.width, layout.clientSize.width);
    EXPECT_GE(selected->expectedPixels.height, layout.clientSize.height);
    EXPECT_TRUE(window.Close().IsOk());
}

TEST_F(StartupWindowWin32Fixture, NativeHitTestMapsBackgroundToCaptionAndOverlayToClient) {
    auto created = StartupWindowTestAccess::CreateHidden(MakeValidSpec(), MakeSnapshot());
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto window = std::move(created).Unwrap();

    auto layout = StartupWindowTestAccess::CurrentPhysicalLayout(window);
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    auto background = StartupWindowTestAccess::QueryNativeHitTestForTest(
        window, static_cast<std::int32_t>(layout.Unwrap().clientSize.width / 2U),
        static_cast<std::int32_t>(layout.Unwrap().clientSize.height / 2U), std::chrono::seconds{5});
    ASSERT_TRUE(background.IsOk()) << background.GetError().Message();
    EXPECT_EQ(background.Unwrap(), static_cast<std::int64_t>(HTCAPTION));

    const std::int32_t brandX =
        static_cast<std::int32_t>((18U * layout.Unwrap().designScaleGridQ) / 50U + 1U);
    const std::int32_t brandY =
        static_cast<std::int32_t>((20U * layout.Unwrap().designScaleGridQ) / 50U + 1U);
    auto overlay = StartupWindowTestAccess::QueryNativeHitTestForTest(window, brandX, brandY,
                                                                      std::chrono::seconds{5});
    ASSERT_TRUE(overlay.IsOk()) << overlay.GetError().Message();
    EXPECT_EQ(overlay.Unwrap(), static_cast<std::int64_t>(HTCLIENT));
    EXPECT_TRUE(window.Close().IsOk());
}

TEST_F(StartupWindowWin32Fixture, CompletedMoveAdoptsNativeOriginWithoutChangingSizingPolicy) {
    auto created = StartupWindowTestAccess::CreateHidden(MakeValidSpec(), MakeSnapshot());
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto window = std::move(created).Unwrap();

    auto initial = StartupWindowTestAccess::CurrentPhysicalLayout(window);
    ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
    const auto before = initial.Unwrap();
    constexpr std::int32_t kMoveOffset = 8;
    ASSERT_TRUE(StartupWindowTestAccess::RequestCompletedMoveForTest(
                    window, before.windowLeft + kMoveOffset, before.windowTop + kMoveOffset)
                    .IsOk());
    ASSERT_TRUE(StartupWindowTestAccess::ProbeResponsive(window, std::chrono::seconds{5}).IsOk());

    auto moved = StartupWindowTestAccess::CurrentPhysicalLayout(window);
    ASSERT_TRUE(moved.IsOk()) << moved.GetError().Message();
    EXPECT_EQ(moved.Unwrap().windowLeft, before.windowLeft + kMoveOffset);
    EXPECT_EQ(moved.Unwrap().windowTop, before.windowTop + kMoveOffset);
    EXPECT_EQ(moved.Unwrap().clientSize, before.clientSize);
    EXPECT_EQ(moved.Unwrap().designScaleGridQ, before.designScaleGridQ);
    EXPECT_EQ(moved.Unwrap().backgroundScalePercent, before.backgroundScalePercent);
    EXPECT_TRUE(window.Close().IsOk());
}

TEST_F(StartupWindowWin32Fixture, DynamicDpiChangeCommitsNewLayoutAndDensityTier) {
    auto created =
        StartupWindowTestAccess::CreateWithInitialDpi(MakeValidSpec(), MakeSnapshot(), 96);
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto window = std::move(created).Unwrap();

    auto initial = StartupWindowTestAccess::CurrentPhysicalLayout(window);
    ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
    const StartupMonitorWorkArea workArea = MakeSyntheticFullHdWorkAreaCenteredOn(initial.Unwrap());

    ASSERT_TRUE(StartupWindowTestAccess::RequestDpiChangeForTest(window, 144, workArea).IsOk());
    ASSERT_TRUE(StartupWindowTestAccess::ProbeResponsive(window, std::chrono::seconds{5}).IsOk());

    auto changed = StartupWindowTestAccess::CurrentPhysicalLayout(window);
    ASSERT_TRUE(changed.IsOk()) << changed.GetError().Message();
    const auto& layout = changed.Unwrap();
    EXPECT_EQ(layout.designScaleGridQ, 75U);
    EXPECT_EQ(layout.clientSize.width, 1'200U);
    EXPECT_EQ(layout.clientSize.height, 675U);
    EXPECT_EQ(layout.backgroundScalePercent, 200U);
    EXPECT_EQ(layout.windowLeft, workArea.left + 360);
    EXPECT_EQ(layout.windowTop, workArea.top + 202);
    EXPECT_TRUE(window.Close().IsOk());
}

TEST_F(StartupWindowWin32Fixture, DynamicDpiTierDecodeFailureIsStickyAndClosesHeadless) {
    auto spec = MakeValidSpec();
    spec.assets.backgrounds[1].physicalPath = FixturePath("missing_2x.png");
    auto created =
        StartupWindowTestAccess::CreateWithInitialDpi(std::move(spec), MakeSnapshot(), 96);
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto window = std::move(created).Unwrap();

    auto initial = StartupWindowTestAccess::CurrentPhysicalLayout(window);
    ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
    const StartupMonitorWorkArea workArea = MakeSyntheticFullHdWorkAreaCenteredOn(initial.Unwrap());
    ASSERT_TRUE(StartupWindowTestAccess::RequestDpiChangeForTest(window, 144, workArea).IsOk());
    ASSERT_TRUE(StartupWindowTestAccess::WaitForTerminal(window, std::chrono::seconds{5}).IsOk());

    auto closed = window.Close();
    ASSERT_TRUE(closed.IsErr());
    EXPECT_EQ(closed.GetError().Code(), ErrorCode::PlatformFailure);
    EXPECT_NE(closed.GetError().Message().find("CreateDecoderFromFilename"), std::string::npos);
    ASSERT_TRUE(closed.GetError().NativeCode().has_value());
    EXPECT_EQ(closed.GetError().NativeCode()->domain, NativeErrorDomain::HResult);
    EXPECT_TRUE(window.Close().IsOk());
}

TEST_F(StartupWindowWin32Fixture, RevealDeadlinePublishesSuppressedTestState) {
    auto spec = MakeValidSpec();
    spec.revealDelay = std::chrono::milliseconds{500};
    const auto started = std::chrono::steady_clock::now();
    auto created = StartupWindowTestAccess::CreateHidden(std::move(spec), MakeSnapshot());
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto window = std::move(created).Unwrap();

    auto revealed = StartupWindowTestAccess::WaitForRevealState(window, std::chrono::seconds{5});
    ASSERT_TRUE(revealed.IsOk()) << revealed.GetError().Message();
    EXPECT_EQ(revealed.Unwrap(), StartupWindowRevealState::SuppressedForTest);
    EXPECT_GE(std::chrono::steady_clock::now() - started, std::chrono::milliseconds{450});
    EXPECT_TRUE(window.Close().IsOk());
}

TEST_F(StartupWindowWin32Fixture, ActivityUsesBoundedNativeTicksAndRemainsResponsive) {
    auto spec = MakeValidSpec();
    spec.revealDelay = std::chrono::milliseconds{0};
    auto snapshot = MakeSnapshot();
    snapshot.activityWithinCurrentGate = true;
    auto created = StartupWindowTestAccess::CreateHidden(std::move(spec), std::move(snapshot));
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto window = std::move(created).Unwrap();

    auto revealed = StartupWindowTestAccess::WaitForRevealState(window, std::chrono::seconds{5});
    ASSERT_TRUE(revealed.IsOk()) << revealed.GetError().Message();
    EXPECT_EQ(revealed.Unwrap(), StartupWindowRevealState::SuppressedForTest);

    const auto started = std::chrono::steady_clock::now();
    auto firstHalf =
        StartupWindowTestAccess::WaitForAnimationDraws(window, 165, std::chrono::seconds{12});
    ASSERT_TRUE(firstHalf.IsOk()) << firstHalf.GetError().Message();
    ASSERT_TRUE(StartupWindowTestAccess::ProbeResponsive(window, std::chrono::seconds{1}).IsOk());

    auto initial = StartupWindowTestAccess::CurrentPhysicalLayout(window);
    ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
    constexpr std::int32_t kMoveOffset = 8;
    ASSERT_TRUE(StartupWindowTestAccess::RequestCompletedMoveForTest(
                    window, initial.Unwrap().windowLeft + kMoveOffset,
                    initial.Unwrap().windowTop + kMoveOffset)
                    .IsOk());
    ASSERT_TRUE(StartupWindowTestAccess::ProbeResponsive(window, std::chrono::seconds{1}).IsOk());
    auto moved = StartupWindowTestAccess::CurrentPhysicalLayout(window);
    ASSERT_TRUE(moved.IsOk()) << moved.GetError().Message();
    EXPECT_EQ(moved.Unwrap().windowLeft, initial.Unwrap().windowLeft + kMoveOffset);
    EXPECT_EQ(moved.Unwrap().windowTop, initial.Unwrap().windowTop + kMoveOffset);

    auto secondHalf =
        StartupWindowTestAccess::WaitForAnimationDraws(window, 165, std::chrono::seconds{12});
    ASSERT_TRUE(secondHalf.IsOk()) << secondHalf.GetError().Message();
    EXPECT_GE(std::chrono::steady_clock::now() - started, std::chrono::seconds{10});
    EXPECT_TRUE(StartupWindowTestAccess::ProbeResponsive(window, std::chrono::seconds{1}).IsOk());
    EXPECT_TRUE(window.Close().IsOk());
}

TEST_F(StartupWindowWin32Fixture, CloseBeforeRevealDeadlineNeverAttemptsNativeShow) {
    auto spec = MakeValidSpec();
    spec.revealDelay = std::chrono::seconds{5};
    auto created = StartupWindowTestAccess::CreateHidden(std::move(spec), MakeSnapshot());
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto window = std::move(created).Unwrap();

    EXPECT_TRUE(window.Close().IsOk());
    auto revealState = StartupWindowTestAccess::CurrentRevealState(window);
    ASSERT_TRUE(revealState.IsOk()) << revealState.GetError().Message();
    EXPECT_EQ(revealState.Unwrap(), StartupWindowRevealState::Waiting);
}

TEST_F(StartupWindowWin32Fixture, PublicCreateRejectsInvalidInputsBeforeStartingNativeLifetime) {
    auto invalidSpec = MakeValidSpec();
    invalidSpec.assets.backgrounds.clear();
    auto rejectedSpec = StartupWindow::Create(std::move(invalidSpec), MakeSnapshot());
    ASSERT_TRUE(rejectedSpec.IsErr());
    EXPECT_EQ(rejectedSpec.GetError().Code(), ErrorCode::InvalidData);

    auto nonBootstrapSnapshot = NextPollingSnapshot(1);
    auto rejectedSnapshot = StartupWindow::Create(MakeValidSpec(), std::move(nonBootstrapSnapshot));
    ASSERT_TRUE(rejectedSnapshot.IsErr());
    EXPECT_EQ(rejectedSnapshot.GetError().Code(), ErrorCode::InvalidData);
}

TEST_F(StartupWindowWin32Fixture, HiddenNativeThreadRespondsUpdatesMovesAndClosesIdempotently) {
    auto created = StartupWindowTestAccess::CreateHidden(MakeValidSpec(), MakeSnapshot());
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    StartupWindow window = std::move(created).Unwrap();

    EXPECT_TRUE(StartupWindowTestAccess::ProbeResponsive(window, std::chrono::seconds{1}).IsOk());
    auto update = window.Update(NextPollingSnapshot(1));
    ASSERT_TRUE(update.IsOk()) << update.GetError().Message();
    EXPECT_EQ(update.Unwrap(), StartupWindowUpdateOutcome::Applied);

    StartupWindow moved = std::move(window);
    EXPECT_TRUE(window.Close().IsOk());
    EXPECT_TRUE(StartupWindowTestAccess::ProbeResponsive(moved, std::chrono::seconds{1}).IsOk());
    EXPECT_TRUE(moved.Close().IsOk());
    EXPECT_TRUE(moved.Close().IsOk());

    auto afterClose = moved.Update(NextPollingSnapshot(2));
    ASSERT_TRUE(afterClose.IsErr());
    EXPECT_EQ(afterClose.GetError().Code(), ErrorCode::InvalidState);
}

TEST_F(StartupWindowWin32Fixture, CreationFailureHandshakeJoinsAfterPartialNativeInitialization) {
    constexpr std::int64_t kInjectedHResult = -2'147'467'259;
    auto failed = StartupWindowTestAccess::CreateWithInitializationFailure(
        MakeValidSpec(), MakeSnapshot(),
        Error(ErrorCode::PlatformFailure, "injected post-HWND initialization failure",
              ErrorSubsystem::Platform,
              NativeErrorCode{.domain = NativeErrorDomain::HResult, .value = kInjectedHResult}));
    ASSERT_TRUE(failed.IsErr());
    EXPECT_EQ(failed.GetError().Message(), "injected post-HWND initialization failure");
    ASSERT_TRUE(failed.GetError().NativeCode().has_value());
    EXPECT_EQ(failed.GetError().NativeCode()->domain, NativeErrorDomain::HResult);
    EXPECT_EQ(failed.GetError().NativeCode()->value, kInjectedHResult);

    auto subsequentCreate = StartupWindowTestAccess::CreateHidden(MakeValidSpec(), MakeSnapshot());
    ASSERT_TRUE(subsequentCreate.IsOk()) << subsequentCreate.GetError().Message();
    auto window = std::move(subsequentCreate).Unwrap();
    EXPECT_TRUE(window.Close().IsOk());
}

TEST_F(StartupWindowWin32Fixture, UserCloseIsReportedOnceAndStartupCanContinueHeadless) {
    auto created = StartupWindowTestAccess::CreateHidden(MakeValidSpec(), MakeSnapshot());
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto window = std::move(created).Unwrap();
    ASSERT_TRUE(StartupWindowTestAccess::RequestUserClose(window).IsOk());

    bool observedClosedByUser = false;
    std::uint64_t nextSequence = 1;
    for (; nextSequence < 500; ++nextSequence) {
        auto update = window.Update(NextPollingSnapshot(nextSequence));
        ASSERT_TRUE(update.IsOk()) << update.GetError().Message();
        if (update.Unwrap() == StartupWindowUpdateOutcome::ClosedByUser) {
            observedClosedByUser = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    ASSERT_TRUE(observedClosedByUser);

    auto repeated = window.Update(NextPollingSnapshot(nextSequence + 1));
    ASSERT_TRUE(repeated.IsErr());
    EXPECT_EQ(repeated.GetError().Code(), ErrorCode::InvalidState);
    EXPECT_TRUE(window.Close().IsOk());
}

TEST_F(StartupWindowWin32Fixture, AsyncFailureIsStickyAndPreservesOriginalNativeCode) {
    constexpr std::int64_t kInjectedHResult = -2'003'232'331;
    auto created = StartupWindowTestAccess::CreateHidden(MakeValidSpec(), MakeSnapshot());
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto window = std::move(created).Unwrap();
    ASSERT_TRUE(
        StartupWindowTestAccess::InjectAsyncFailure(
            window,
            Error(ErrorCode::PlatformFailure, "injected EndDraw failure", ErrorSubsystem::Platform,
                  NativeErrorCode{.domain = NativeErrorDomain::HResult, .value = kInjectedHResult}))
            .IsOk());

    std::optional<Error> observedFailure;
    for (std::uint64_t sequence = 1; sequence < 500; ++sequence) {
        auto update = window.Update(NextPollingSnapshot(sequence));
        if (update.IsErr()) {
            observedFailure = std::move(update).TakeError();
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    ASSERT_TRUE(observedFailure.has_value());
    EXPECT_EQ(observedFailure->Message(), "injected EndDraw failure");
    ASSERT_TRUE(observedFailure->NativeCode().has_value());
    EXPECT_EQ(observedFailure->NativeCode()->domain, NativeErrorDomain::HResult);
    EXPECT_EQ(observedFailure->NativeCode()->value, kInjectedHResult);
    EXPECT_TRUE(window.Close().IsOk());
}

TEST_F(StartupWindowWin32Fixture, CloseReturnsUnconsumedAsyncFailureAfterJoining) {
    constexpr std::int64_t kInjectedHResult = -2'147'467'259;
    auto created = StartupWindowTestAccess::CreateHidden(MakeValidSpec(), MakeSnapshot());
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto window = std::move(created).Unwrap();
    ASSERT_TRUE(
        StartupWindowTestAccess::InjectAsyncFailure(
            window,
            Error(ErrorCode::PlatformFailure, "unconsumed native failure", ErrorSubsystem::Platform,
                  NativeErrorCode{.domain = NativeErrorDomain::HResult, .value = kInjectedHResult}))
            .IsOk());
    ASSERT_TRUE(StartupWindowTestAccess::WaitForTerminal(window, std::chrono::seconds{1}).IsOk());

    auto close = window.Close();
    ASSERT_TRUE(close.IsErr());
    EXPECT_EQ(close.GetError().Message(), "unconsumed native failure");
    ASSERT_TRUE(close.GetError().NativeCode().has_value());
    EXPECT_EQ(close.GetError().NativeCode()->value, kInjectedHResult);
    EXPECT_TRUE(window.Close().IsOk());
}

TEST_F(StartupWindowWin32Fixture, DestructorProvidesNoThrowCloseAndJoinFallback) {
    {
        auto created = StartupWindowTestAccess::CreateHidden(MakeValidSpec(), MakeSnapshot());
        ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
        auto window = std::move(created).Unwrap();
        ASSERT_TRUE(
            StartupWindowTestAccess::ProbeResponsive(window, std::chrono::seconds{1}).IsOk());
    }

    auto subsequentCreate = StartupWindowTestAccess::CreateHidden(MakeValidSpec(), MakeSnapshot());
    ASSERT_TRUE(subsequentCreate.IsOk()) << subsequentCreate.GetError().Message();
    auto subsequentWindow = std::move(subsequentCreate).Unwrap();
    EXPECT_TRUE(subsequentWindow.Close().IsOk());
}

TEST_F(StartupWindowWin32Fixture, WrongOwnerThreadIsRejectedWithoutLosingMainThreadCleanup) {
    auto created = StartupWindowTestAccess::CreateHidden(MakeValidSpec(), MakeSnapshot());
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto window = std::move(created).Unwrap();

    std::optional<Result<StartupWindowUpdateOutcome>> crossThreadUpdate;
    std::thread foreignThread([&window, &crossThreadUpdate] {
        crossThreadUpdate.emplace(window.Update(NextPollingSnapshot(1)));
    });
    foreignThread.join();

    ASSERT_TRUE(crossThreadUpdate.has_value());
    ASSERT_TRUE(crossThreadUpdate->IsErr());
    EXPECT_EQ(crossThreadUpdate->GetError().Code(), ErrorCode::InvalidState);

    std::optional<Result<void>> crossThreadClose;
    std::thread foreignCloseThread(
        [&window, &crossThreadClose] { crossThreadClose.emplace(window.Close()); });
    foreignCloseThread.join();
    ASSERT_TRUE(crossThreadClose.has_value());
    ASSERT_TRUE(crossThreadClose->IsErr());
    EXPECT_EQ(crossThreadClose->GetError().Code(), ErrorCode::InvalidState);

    auto mainThreadUpdate = window.Update(NextPollingSnapshot(1));
    ASSERT_TRUE(mainThreadUpdate.IsOk()) << mainThreadUpdate.GetError().Message();
    EXPECT_TRUE(window.Close().IsOk());
}

} // namespace
