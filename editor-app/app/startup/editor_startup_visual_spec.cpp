#include "editor_startup_visual_spec.h"

#include "engine/core/error/error_code.h"

#include <chrono>
#include <filesystem>

namespace duct::editor {

namespace {

[[nodiscard]] constexpr auto Typography(float fontSize, float minimumFontSize,
                                        startup_presentation::StartupTextAlignment alignment =
                                            startup_presentation::StartupTextAlignment::Leading)
    -> startup_presentation::DipTypography {
    return startup_presentation::DipTypography{
        .fontSize = fontSize,
        .minimumFontSize = minimumFontSize,
        .alignment = alignment,
    };
}

} // namespace

auto BuildEditorStartupVisualSpec(const std::filesystem::path& physicalEngineResourceRoot)
    -> Result<startup_presentation::StartupSplashSpec> {
    if (physicalEngineResourceRoot.empty() || !physicalEngineResourceRoot.is_absolute()) {
        return Result<startup_presentation::StartupSplashSpec>::Err(
            ErrorCode::InvalidPath,
            "Editor startup visual spec requires an absolute physical engine resource root",
            ErrorSubsystem::Editor);
    }

    const std::filesystem::path bundleRoot =
        (physicalEngineResourceRoot / "startup" / "editor").lexically_normal();
    using namespace startup_presentation;
    return Result<StartupSplashSpec>::Ok(StartupSplashSpec{
        .assets =
            StartupSplashAssets{
                .backgrounds =
                    {
                        StartupImageVariant{
                            .scalePercent = 100,
                            .physicalPath = bundleRoot / "editor_startup_background_1x.jpg",
                            .expectedPixels = PixelSize{.width = 800, .height = 450},
                        },
                        StartupImageVariant{
                            .scalePercent = 200,
                            .physicalPath = bundleRoot / "editor_startup_background_2x.jpg",
                            .expectedPixels = PixelSize{.width = 1600, .height = 900},
                        },
                        StartupImageVariant{
                            .scalePercent = 400,
                            .physicalPath = bundleRoot / "editor_startup_background_4x.jpg",
                            .expectedPixels = PixelSize{.width = 3200, .height = 1800},
                        },
                    },
            },
        .layout =
            StartupSplashLayout{
                .preferredClientSize = DipSize{.width = 800.0F, .height = 450.0F},
                .brand = DipRect{.x = 18.0F, .y = 20.0F, .width = 200.0F, .height = 16.0F},
                .action = DipRect{.x = 20.0F, .y = 342.0F, .width = 240.0F, .height = 12.0F},
                .subject = DipRect{.x = 20.0F, .y = 358.0F, .width = 370.0F, .height = 26.0F},
                .status = DipRect{.x = 20.0F, .y = 388.0F, .width = 460.0F, .height = 16.0F},
                .version = DipRect{.x = 610.0F, .y = 422.0F, .width = 168.0F, .height = 12.0F},
                .progress = DipRect{.x = 18.0F, .y = 414.0F, .width = 680.0F, .height = 6.0F},
            },
        .style =
            StartupSplashStyle{
                .monoFont = bundleRoot / "fonts" / "JetBrainsMono-Regular.ttf",
                .subjectFont = bundleRoot / "fonts" / "Inter-Regular.ttf",
                .textPrimary = EditorStartupPalette::kTextPrimary,
                .textSecondary = EditorStartupPalette::kTextSecondary,
                .progressTrack = EditorStartupPalette::kProgressTrack,
                .progressFill = EditorStartupPalette::kProgressFill,
                .brandTypography = Typography(9.0F, 9.0F),
                .actionTypography = Typography(9.0F, 9.0F),
                .subjectTypography = Typography(22.0F, 14.0F),
                .statusTypography = Typography(10.0F, 10.0F),
                .versionTypography = Typography(9.0F, 9.0F, StartupTextAlignment::Trailing),
            },
        .placement = StartupWindowPlacement::CursorMonitorWithPrimaryFallback,
        .revealDelay = std::chrono::milliseconds{120},
    });
}

} // namespace duct::editor
