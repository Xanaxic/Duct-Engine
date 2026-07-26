#include "engine/platform/startup_presentation/startup_window_internal.h"

#include "startup_window_test_support.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <thread>
#include <utility>

namespace {

using duct::ErrorCode;
using duct::Result;
using duct::startup_presentation::DipRect;
using duct::startup_presentation::DipTypography;
using duct::startup_presentation::PixelSize;
using duct::startup_presentation::RgbaColor;
using duct::startup_presentation::StartupImageVariant;
using duct::startup_presentation::StartupSplashSnapshot;
using duct::startup_presentation::StartupSplashSpec;
using duct::startup_presentation::StartupTextAlignment;
using duct::startup_presentation::StartupWindowPlacement;
using duct::startup_presentation::detail::LatestStartupSnapshotMailbox;
using duct::startup_presentation::detail::StartupWindowTerminalKind;
using duct::startup_presentation::detail::StartupWindowTerminalMailbox;
using duct::startup_presentation::detail::ValidateStartupSplashSnapshot;
using duct::startup_presentation::detail::ValidateStartupSplashSpec;
using duct::startup_presentation::test::FixturePath;
using duct::startup_presentation::test::MakeSnapshot;
using duct::startup_presentation::test::MakeValidSpec;

void ExpectInvalid(const Result<void>& result) {
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(StartupWindowModel, ValidatesFrozenVisualSpecAndAllowsAdditionalOrderedDensityTier) {
    auto spec = MakeValidSpec();
    EXPECT_TRUE(ValidateStartupSplashSpec(spec).IsOk());

    spec.assets.backgrounds.insert(spec.assets.backgrounds.begin() + 2,
                                   StartupImageVariant{
                                       .scalePercent = 300,
                                       .physicalPath = FixturePath("background_3x.png"),
                                       .expectedPixels = PixelSize{.width = 2400, .height = 1350},
                                   });
    EXPECT_TRUE(ValidateStartupSplashSpec(spec).IsOk());
}

TEST(StartupWindowModel, RejectsInvalidClientAndSlotGeometry) {
    auto spec = MakeValidSpec();
    spec.layout.preferredClientSize.width = 0.0F;
    ExpectInvalid(ValidateStartupSplashSpec(spec));

    spec = MakeValidSpec();
    spec.layout.preferredClientSize.width = 801.0F;
    ExpectInvalid(ValidateStartupSplashSpec(spec));

    spec = MakeValidSpec();
    spec.layout.preferredClientSize.height = std::numeric_limits<float>::infinity();
    ExpectInvalid(ValidateStartupSplashSpec(spec));

    spec = MakeValidSpec();
    spec.layout.status.width = 0.0F;
    ExpectInvalid(ValidateStartupSplashSpec(spec));

    spec = MakeValidSpec();
    spec.layout.version.x = 700.0F;
    spec.layout.version.width = 120.0F;
    ExpectInvalid(ValidateStartupSplashSpec(spec));

    spec = MakeValidSpec();
    spec.layout.version = spec.layout.progress;
    ExpectInvalid(ValidateStartupSplashSpec(spec));
}

TEST(StartupWindowModel, RejectsIncompleteOrIncoherentBackgroundCatalog) {
    auto spec = MakeValidSpec();
    spec.assets.backgrounds.clear();
    ExpectInvalid(ValidateStartupSplashSpec(spec));

    spec = MakeValidSpec();
    spec.assets.backgrounds.erase(spec.assets.backgrounds.begin() + 1);
    ExpectInvalid(ValidateStartupSplashSpec(spec));

    spec = MakeValidSpec();
    std::swap(spec.assets.backgrounds[0], spec.assets.backgrounds[1]);
    ExpectInvalid(ValidateStartupSplashSpec(spec));

    spec = MakeValidSpec();
    spec.assets.backgrounds[1].scalePercent = 100;
    ExpectInvalid(ValidateStartupSplashSpec(spec));

    spec = MakeValidSpec();
    spec.assets.backgrounds[0].physicalPath = "relative/background.png";
    ExpectInvalid(ValidateStartupSplashSpec(spec));

    spec = MakeValidSpec();
    ++spec.assets.backgrounds[2].expectedPixels.width;
    ExpectInvalid(ValidateStartupSplashSpec(spec));
}

TEST(StartupWindowModel, RejectsInvalidStylePlacementAndRevealDelay) {
    auto spec = MakeValidSpec();
    spec.style.monoFont = "relative/font.ttf";
    ExpectInvalid(ValidateStartupSplashSpec(spec));

    spec = MakeValidSpec();
    spec.style.textPrimary.red = 1.01F;
    ExpectInvalid(ValidateStartupSplashSpec(spec));

    spec = MakeValidSpec();
    spec.style.progressFill.alpha = std::numeric_limits<float>::quiet_NaN();
    ExpectInvalid(ValidateStartupSplashSpec(spec));

    spec = MakeValidSpec();
    spec.style.subjectTypography.minimumFontSize = 23.0F;
    ExpectInvalid(ValidateStartupSplashSpec(spec));

    spec = MakeValidSpec();
    spec.style.versionTypography.alignment = static_cast<StartupTextAlignment>(255);
    ExpectInvalid(ValidateStartupSplashSpec(spec));

    spec = MakeValidSpec();
    spec.placement = static_cast<StartupWindowPlacement>(255);
    ExpectInvalid(ValidateStartupSplashSpec(spec));

    spec = MakeValidSpec();
    spec.revealDelay = std::chrono::milliseconds{-1};
    ExpectInvalid(ValidateStartupSplashSpec(spec));
}

TEST(StartupWindowModel, ValidatesOwnedSingleLineUtf8AndBoundedProgress) {
    auto snapshot = MakeSnapshot();
    EXPECT_TRUE(ValidateStartupSplashSnapshot(snapshot).IsOk());

    const std::string invalidUtf8{"\xF0\x28\x8C\x28", 4};
    const std::array textFields = {
        &StartupSplashSnapshot::brand,   &StartupSplashSnapshot::action,
        &StartupSplashSnapshot::subject, &StartupSplashSnapshot::status,
        &StartupSplashSnapshot::version,
    };
    for (const auto field : textFields) {
        snapshot = MakeSnapshot();
        snapshot.*field = invalidUtf8;
        ExpectInvalid(ValidateStartupSplashSnapshot(snapshot));
    }

    snapshot = MakeSnapshot();
    snapshot.status = "Loading\nnext line";
    ExpectInvalid(ValidateStartupSplashSnapshot(snapshot));

    snapshot = MakeSnapshot();
    snapshot.progressDenominator = 0;
    ExpectInvalid(ValidateStartupSplashSnapshot(snapshot));

    snapshot = MakeSnapshot();
    snapshot.progressNumerator = 11;
    ExpectInvalid(ValidateStartupSplashSnapshot(snapshot));

    snapshot = MakeSnapshot();
    snapshot.progressNumerator = 1;
    ExpectInvalid(ValidateStartupSplashSnapshot(snapshot));
}

TEST(StartupWindowMailbox, BootstrapSequenceZeroIsValidAndTakeConsumesTheSlot) {
    LatestStartupSnapshotMailbox mailbox;
    auto snapshot = MakeSnapshot(0);
    ASSERT_TRUE(mailbox.Publish(snapshot).IsOk());

    snapshot.subject = "caller mutation";
    const auto taken = mailbox.TakeLatest();
    ASSERT_TRUE(taken.has_value());
    EXPECT_EQ(taken->sequence, 0U);
    EXPECT_EQ(taken->subject, "锻造工作区 / Forge Workspace");
    EXPECT_FALSE(mailbox.TakeLatest().has_value());
}

TEST(StartupWindowMailbox, CoalescesPendingUpdatesToTheLatestOwnedSnapshot) {
    LatestStartupSnapshotMailbox mailbox;
    ASSERT_TRUE(mailbox.Publish(MakeSnapshot(0)).IsOk());
    auto first = MakeSnapshot(1);
    first.progressNumerator = 1;
    auto second = MakeSnapshot(2);
    second.progressNumerator = 2;
    auto third = MakeSnapshot(3);
    third.progressNumerator = 3;
    third.subject = "latest subject";

    ASSERT_TRUE(mailbox.Publish(std::move(first)).IsOk());
    ASSERT_TRUE(mailbox.Publish(std::move(second)).IsOk());
    ASSERT_TRUE(mailbox.Publish(std::move(third)).IsOk());

    const auto taken = mailbox.TakeLatest();
    ASSERT_TRUE(taken.has_value());
    EXPECT_EQ(taken->sequence, 3U);
    EXPECT_EQ(taken->subject, "latest subject");
}

TEST(StartupWindowMailbox, RejectsDuplicateStaleInvalidAndRegressingUpdatesWithoutOverwrite) {
    LatestStartupSnapshotMailbox mailbox;
    ASSERT_TRUE(mailbox.Publish(MakeSnapshot(0)).IsOk());
    auto accepted = MakeSnapshot(4);
    accepted.progressNumerator = 5;
    accepted.progressDenominator = 10;
    accepted.subject = "accepted";
    ASSERT_TRUE(mailbox.Publish(accepted).IsOk());

    auto duplicate = accepted;
    duplicate.subject = "duplicate";
    ExpectInvalid(mailbox.Publish(std::move(duplicate)));

    auto stale = accepted;
    stale.sequence = 3;
    stale.subject = "stale";
    ExpectInvalid(mailbox.Publish(std::move(stale)));

    auto invalid = accepted;
    invalid.sequence = 5;
    invalid.progressDenominator = 0;
    ExpectInvalid(mailbox.Publish(std::move(invalid)));

    auto regressing = accepted;
    regressing.sequence = 6;
    regressing.progressNumerator = 1;
    regressing.progressDenominator = 3;
    ExpectInvalid(mailbox.Publish(std::move(regressing)));

    const auto taken = mailbox.TakeLatest();
    ASSERT_TRUE(taken.has_value());
    EXPECT_EQ(taken->sequence, 4U);
    EXPECT_EQ(taken->subject, "accepted");

    auto later = MakeSnapshot(7);
    later.progressNumerator = 2;
    later.progressDenominator = 3;
    EXPECT_TRUE(mailbox.Publish(std::move(later)).IsOk());
}

TEST(StartupWindowMailbox, TransfersOwnedSnapshotAcrossProducerAndConsumerThreads) {
    LatestStartupSnapshotMailbox mailbox;
    auto snapshot = MakeSnapshot(0);
    snapshot.subject = "跨线程 owned snapshot";

    std::optional<Result<void>> publishResult;
    std::thread producer([&mailbox, &snapshot, &publishResult] {
        publishResult.emplace(mailbox.Publish(std::move(snapshot)));
    });
    producer.join();
    ASSERT_TRUE(publishResult.has_value());
    ASSERT_TRUE(publishResult->IsOk());

    std::optional<StartupSplashSnapshot> consumed;
    std::thread consumer([&mailbox, &consumed] { consumed = mailbox.TakeLatest(); });
    consumer.join();
    ASSERT_TRUE(consumed.has_value());
    EXPECT_EQ(consumed->sequence, 0U);
    EXPECT_EQ(consumed->subject, "跨线程 owned snapshot");
}

TEST(StartupWindowMailbox, RejectsAFirstPublishThatBypassesBootstrapSequenceZero) {
    LatestStartupSnapshotMailbox mailbox;
    auto snapshot = MakeSnapshot(1);
    snapshot.progressNumerator = 1;
    ExpectInvalid(mailbox.Publish(std::move(snapshot)));
    EXPECT_FALSE(mailbox.TakeLatest().has_value());
}

TEST(StartupWindowMailbox, ComparesChangingRationalDenominatorsWithoutOverflow) {
    LatestStartupSnapshotMailbox mailbox;
    ASSERT_TRUE(mailbox.Publish(MakeSnapshot(0)).IsOk());

    auto nearComplete = MakeSnapshot(1);
    nearComplete.progressNumerator = std::numeric_limits<std::uint64_t>::max() - 1;
    nearComplete.progressDenominator = std::numeric_limits<std::uint64_t>::max();
    ASSERT_TRUE(mailbox.Publish(std::move(nearComplete)).IsOk());

    auto complete = MakeSnapshot(2);
    complete.progressNumerator = std::numeric_limits<std::uint64_t>::max();
    complete.progressDenominator = std::numeric_limits<std::uint64_t>::max();
    EXPECT_TRUE(mailbox.Publish(std::move(complete)).IsOk());

    const auto taken = mailbox.TakeLatest();
    ASSERT_TRUE(taken.has_value());
    EXPECT_EQ(taken->sequence, 2U);
    EXPECT_EQ(taken->progressNumerator, std::numeric_limits<std::uint64_t>::max());
}

TEST(StartupWindowTerminalMailbox, FirstNativeFailureWinsAndIsDeliveredOnlyOnce) {
    StartupWindowTerminalMailbox terminal;
    terminal.ReportFailure(duct::Error(duct::ErrorCode::PlatformFailure, "first failure",
                                       duct::ErrorSubsystem::Platform));
    terminal.ReportFailure(duct::Error(duct::ErrorCode::BackendFailure, "late failure",
                                       duct::ErrorSubsystem::Rendering));

    EXPECT_TRUE(terminal.IsTerminal());
    const auto event = terminal.Take();
    ASSERT_TRUE(event.has_value());
    EXPECT_EQ(event->kind, StartupWindowTerminalKind::Failed);
    ASSERT_TRUE(event->failure.has_value());
    EXPECT_EQ(event->failure->Message(), "first failure");
    EXPECT_FALSE(terminal.Take().has_value());
    EXPECT_TRUE(terminal.IsTerminal());
}

TEST(StartupWindowTerminalMailbox, PreservesTheOriginalNativeFailureDiagnostic) {
    constexpr std::int64_t kNativeFailure = -2'003'232'331;
    StartupWindowTerminalMailbox terminal;
    terminal.ReportFailure(
        duct::Error(duct::ErrorCode::PlatformFailure, "original EndDraw failure",
                    duct::ErrorSubsystem::Platform,
                    duct::NativeErrorCode{.domain = duct::NativeErrorDomain::HResult,
                                          .value = kNativeFailure}));
    terminal.ReportFailure(duct::Error(duct::ErrorCode::BackendFailure, "late failure",
                                       duct::ErrorSubsystem::Rendering));

    auto event = terminal.Take();
    ASSERT_TRUE(event.has_value());
    ASSERT_EQ(event->kind, StartupWindowTerminalKind::Failed);
    ASSERT_TRUE(event->failure.has_value());
    EXPECT_EQ(event->failure->Message(), "original EndDraw failure");
    ASSERT_TRUE(event->failure->NativeCode().has_value());
    EXPECT_EQ(event->failure->NativeCode()->domain, duct::NativeErrorDomain::HResult);
    EXPECT_EQ(event->failure->NativeCode()->value, kNativeFailure);
}

} // namespace
