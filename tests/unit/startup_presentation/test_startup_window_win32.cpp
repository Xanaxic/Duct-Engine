#include "engine/platform/startup_presentation/startup_window_internal.h"

#include "startup_window_fixture_win32.h"
#include "startup_window_test_support.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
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
using duct::startup_presentation::detail::StartupWindowTestAccess;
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

TEST_F(StartupWindowWin32Fixture, ManifestMakesPerMonitorV2CapabilityAvailable) {
    const auto capability = StartupWindow::QueryCapability();
    EXPECT_TRUE(std::holds_alternative<StartupWindowAvailable>(capability));
}

TEST_F(StartupWindowWin32Fixture, InitialCursorMonitorLayoutSelectsACoveringDensityTier) {
    const auto spec = MakeValidSpec();
    auto created = StartupWindow::Create(spec, MakeSnapshot());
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
    auto created = StartupWindow::Create(MakeValidSpec(), MakeSnapshot());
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

    auto subsequentCreate = StartupWindow::Create(MakeValidSpec(), MakeSnapshot());
    ASSERT_TRUE(subsequentCreate.IsOk()) << subsequentCreate.GetError().Message();
    auto window = std::move(subsequentCreate).Unwrap();
    EXPECT_TRUE(window.Close().IsOk());
}

TEST_F(StartupWindowWin32Fixture, UserCloseIsReportedOnceAndStartupCanContinueHeadless) {
    auto created = StartupWindow::Create(MakeValidSpec(), MakeSnapshot());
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
    auto created = StartupWindow::Create(MakeValidSpec(), MakeSnapshot());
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
    auto created = StartupWindow::Create(MakeValidSpec(), MakeSnapshot());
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
        auto created = StartupWindow::Create(MakeValidSpec(), MakeSnapshot());
        ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
        auto window = std::move(created).Unwrap();
        ASSERT_TRUE(
            StartupWindowTestAccess::ProbeResponsive(window, std::chrono::seconds{1}).IsOk());
    }

    auto subsequentCreate = StartupWindow::Create(MakeValidSpec(), MakeSnapshot());
    ASSERT_TRUE(subsequentCreate.IsOk()) << subsequentCreate.GetError().Message();
    auto subsequentWindow = std::move(subsequentCreate).Unwrap();
    EXPECT_TRUE(subsequentWindow.Close().IsOk());
}

TEST_F(StartupWindowWin32Fixture, WrongOwnerThreadIsRejectedWithoutLosingMainThreadCleanup) {
    auto created = StartupWindow::Create(MakeValidSpec(), MakeSnapshot());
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
