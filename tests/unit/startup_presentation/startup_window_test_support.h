#pragma once

#include "engine/platform/startup_presentation/startup_window.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

#if defined(DUCT_PLATFORM_WINDOWS)
#include <process.h>
#endif

namespace duct::startup_presentation::test {

[[nodiscard]] inline auto FixturePath(std::string_view filename) -> std::filesystem::path {
#if defined(DUCT_PLATFORM_WINDOWS)
    static const std::filesystem::path fixtureRoot =
        std::filesystem::temp_directory_path() /
        ("duct_startup_presentation_fixture_" + std::to_string(_getpid()));
#else
    static const std::filesystem::path fixtureRoot =
        std::filesystem::temp_directory_path() / "duct_startup_presentation_fixture";
#endif
    return fixtureRoot / filename;
}

[[nodiscard]] inline auto Typography(float size, float minimum,
                                     StartupTextAlignment alignment = StartupTextAlignment::Leading)
    -> DipTypography {
    return DipTypography{
        .fontSize = size,
        .minimumFontSize = minimum,
        .alignment = alignment,
    };
}

[[nodiscard]] inline auto MakeValidSpec() -> StartupSplashSpec {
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

[[nodiscard]] inline auto MakeSnapshot(std::uint64_t sequence = 0) -> StartupSplashSnapshot {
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

} // namespace duct::startup_presentation::test
