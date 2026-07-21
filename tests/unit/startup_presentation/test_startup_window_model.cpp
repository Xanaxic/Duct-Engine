#include "engine/platform/startup_presentation/startup_window_internal.h"

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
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
using duct::startup_presentation::detail::ValidateStartupSplashSnapshot;
using duct::startup_presentation::detail::ValidateStartupSplashSpec;

[[nodiscard]] auto FixturePath(std::string_view filename) -> std::filesystem::path {
    return std::filesystem::temp_directory_path() / "duct_startup_presentation_fixture" / filename;
}

[[nodiscard]] auto Typography(float size, float minimum,
                              StartupTextAlignment alignment = StartupTextAlignment::Leading)
    -> DipTypography {
    return DipTypography{
        .fontSize = size,
        .minimumFontSize = minimum,
        .alignment = alignment,
    };
}

[[nodiscard]] auto MakeValidSpec() -> StartupSplashSpec {
    return StartupSplashSpec{
        .assets =
            {
                .backgrounds =
                    {
                        StartupImageVariant{
                            .scalePercent = 100,
                            .physicalPath = FixturePath("background_1x.png"),
                            .expectedPixels = PixelSize{.width = 800, .height = 450},
                        },
                        StartupImageVariant{
                            .scalePercent = 200,
                            .physicalPath = FixturePath("background_2x.png"),
                            .expectedPixels = PixelSize{.width = 1600, .height = 900},
                        },
                        StartupImageVariant{
                            .scalePercent = 400,
                            .physicalPath = FixturePath("background_4x.png"),
                            .expectedPixels = PixelSize{.width = 3200, .height = 1800},
                        },
                    },
            },
        .layout =
            {
                .preferredClientSize = {.width = 800.0F, .height = 450.0F},
                .brand = DipRect{.x = 18.0F, .y = 20.0F, .width = 200.0F, .height = 16.0F},
                .action = DipRect{.x = 20.0F, .y = 342.0F, .width = 240.0F, .height = 12.0F},
                .subject = DipRect{.x = 20.0F, .y = 358.0F, .width = 370.0F, .height = 26.0F},
                .status = DipRect{.x = 20.0F, .y = 388.0F, .width = 460.0F, .height = 16.0F},
                .version = DipRect{.x = 610.0F, .y = 422.0F, .width = 168.0F, .height = 12.0F},
                .progress = DipRect{.x = 18.0F, .y = 414.0F, .width = 680.0F, .height = 6.0F},
            },
        .style =
            {
                .monoFont = FixturePath("JetBrainsMono-Regular.ttf"),
                .subjectFont = FixturePath("Inter-Regular.ttf"),
                .textPrimary = RgbaColor{.red = 0.9F, .green = 0.9F, .blue = 0.9F, .alpha = 1.0F},
                .textSecondary = RgbaColor{.red = 0.6F, .green = 0.6F, .blue = 0.6F, .alpha = 1.0F},
                .progressTrack =
                    RgbaColor{.red = 0.08F, .green = 0.08F, .blue = 0.08F, .alpha = 1.0F},
                .progressFill =
                    RgbaColor{.red = 0.95F, .green = 0.24F, .blue = 0.02F, .alpha = 1.0F},
                .brandTypography = Typography(9.0F, 9.0F),
                .actionTypography = Typography(9.0F, 9.0F),
                .subjectTypography = Typography(22.0F, 14.0F),
                .statusTypography = Typography(10.0F, 10.0F),
                .versionTypography = Typography(9.0F, 9.0F, StartupTextAlignment::Trailing),
            },
        .placement = StartupWindowPlacement::CursorMonitorWithPrimaryFallback,
        .revealDelay = std::chrono::milliseconds{120},
    };
}

[[nodiscard]] auto MakeSnapshot(std::uint64_t sequence = 0) -> StartupSplashSnapshot {
    return StartupSplashSnapshot{
        .sequence = sequence,
        .brand = "DUCT ENGINE",
        .action = "OPENING PROJECT",
        .subject = "锻造工作区 / Forge Workspace",
        .status = "Initializing render runtime...",
        .version = "DUCT EDITOR 0.1",
        .progressNumerator = sequence,
        .progressDenominator = 10,
        .activityWithinCurrentGate = false,
    };
}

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

} // namespace
