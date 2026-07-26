#include "editor-app/app/startup/editor_startup_visual_spec.h"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>

namespace {

namespace startup = duct::startup_presentation;

[[nodiscard]] auto AbsoluteFixtureRoot() -> std::filesystem::path {
    return (std::filesystem::temp_directory_path() / "duct_editor_startup_visual_spec" /
            "resources" / "engine")
        .lexically_normal();
}

TEST(EditorStartupVisualSpecTest, RejectsNonAbsolutePhysicalResourceRoot) {
    auto empty = duct::editor::BuildEditorStartupVisualSpec({});
    ASSERT_TRUE(empty.IsErr());
    EXPECT_EQ(empty.GetError().Code(), duct::ErrorCode::InvalidPath);
    EXPECT_EQ(empty.GetError().Subsystem(), duct::ErrorSubsystem::Editor);

    auto relative = duct::editor::BuildEditorStartupVisualSpec("resources/engine");
    ASSERT_TRUE(relative.IsErr());
    EXPECT_EQ(relative.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST(EditorStartupVisualSpecTest, BuildsFrozenLooseBundleAssetCatalog) {
    const std::filesystem::path resourceRoot = AbsoluteFixtureRoot();
    auto result = duct::editor::BuildEditorStartupVisualSpec(resourceRoot);
    ASSERT_TRUE(result.IsOk()) << duct::FormatError(result.GetError());
    const startup::StartupSplashSpec& spec = result.Unwrap();
    const std::filesystem::path bundleRoot = resourceRoot / "startup" / "editor";

    ASSERT_EQ(spec.assets.backgrounds.size(), 3U);
    EXPECT_EQ(spec.assets.backgrounds[0],
              (startup::StartupImageVariant{
                  .scalePercent = 100,
                  .physicalPath = bundleRoot / "editor_startup_background_1x.jpg",
                  .expectedPixels = startup::PixelSize{.width = 800, .height = 450},
              }));
    EXPECT_EQ(spec.assets.backgrounds[1],
              (startup::StartupImageVariant{
                  .scalePercent = 200,
                  .physicalPath = bundleRoot / "editor_startup_background_2x.jpg",
                  .expectedPixels = startup::PixelSize{.width = 1600, .height = 900},
              }));
    EXPECT_EQ(spec.assets.backgrounds[2],
              (startup::StartupImageVariant{
                  .scalePercent = 400,
                  .physicalPath = bundleRoot / "editor_startup_background_4x.jpg",
                  .expectedPixels = startup::PixelSize{.width = 3200, .height = 1800},
              }));
    EXPECT_EQ(spec.style.monoFont, bundleRoot / "fonts" / "JetBrainsMono-Regular.ttf");
    EXPECT_EQ(spec.style.subjectFont, bundleRoot / "fonts" / "Inter-Regular.ttf");
}

TEST(EditorStartupVisualSpecTest, BuildsFrozenProductLayoutPaletteAndTypography) {
    auto result = duct::editor::BuildEditorStartupVisualSpec(AbsoluteFixtureRoot());
    ASSERT_TRUE(result.IsOk()) << duct::FormatError(result.GetError());
    const startup::StartupSplashSpec& spec = result.Unwrap();

    EXPECT_EQ(spec.layout.preferredClientSize,
              (startup::DipSize{.width = 800.0F, .height = 450.0F}));
    EXPECT_EQ(spec.layout.brand,
              (startup::DipRect{.x = 18.0F, .y = 20.0F, .width = 200.0F, .height = 16.0F}));
    EXPECT_EQ(spec.layout.action,
              (startup::DipRect{.x = 20.0F, .y = 342.0F, .width = 240.0F, .height = 12.0F}));
    EXPECT_EQ(spec.layout.subject,
              (startup::DipRect{.x = 20.0F, .y = 358.0F, .width = 370.0F, .height = 26.0F}));
    EXPECT_EQ(spec.layout.status,
              (startup::DipRect{.x = 20.0F, .y = 388.0F, .width = 460.0F, .height = 16.0F}));
    EXPECT_EQ(spec.layout.version,
              (startup::DipRect{.x = 610.0F, .y = 422.0F, .width = 168.0F, .height = 12.0F}));
    EXPECT_EQ(spec.layout.progress,
              (startup::DipRect{.x = 18.0F, .y = 414.0F, .width = 680.0F, .height = 6.0F}));

    EXPECT_EQ(spec.style.textPrimary, duct::editor::EditorStartupPalette::kTextPrimary);
    EXPECT_EQ(spec.style.textSecondary, duct::editor::EditorStartupPalette::kTextSecondary);
    EXPECT_EQ(spec.style.progressTrack, duct::editor::EditorStartupPalette::kProgressTrack);
    EXPECT_EQ(spec.style.progressFill, duct::editor::EditorStartupPalette::kProgressFill);
    EXPECT_EQ(spec.style.brandTypography, (startup::DipTypography{
                                              .fontSize = 9.0F,
                                              .minimumFontSize = 9.0F,
                                              .alignment = startup::StartupTextAlignment::Leading,
                                          }));
    EXPECT_EQ(spec.style.actionTypography, spec.style.brandTypography);
    EXPECT_EQ(spec.style.subjectTypography, (startup::DipTypography{
                                                .fontSize = 22.0F,
                                                .minimumFontSize = 14.0F,
                                                .alignment = startup::StartupTextAlignment::Leading,
                                            }));
    EXPECT_EQ(spec.style.statusTypography, (startup::DipTypography{
                                               .fontSize = 10.0F,
                                               .minimumFontSize = 10.0F,
                                               .alignment = startup::StartupTextAlignment::Leading,
                                           }));
    EXPECT_EQ(spec.style.versionTypography,
              (startup::DipTypography{
                  .fontSize = 9.0F,
                  .minimumFontSize = 9.0F,
                  .alignment = startup::StartupTextAlignment::Trailing,
              }));
    EXPECT_EQ(spec.placement, startup::StartupWindowPlacement::CursorMonitorWithPrimaryFallback);
    EXPECT_EQ(spec.revealDelay, std::chrono::milliseconds{120});
}

} // namespace
