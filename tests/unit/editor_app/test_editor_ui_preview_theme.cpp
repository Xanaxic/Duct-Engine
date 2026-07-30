#include "editor-app/app/preview/editor_ui_preview_theme.h"

#include "engine/ui/ui_theme/ui_theme.h"

#include <gtest/gtest.h>

#include <cstddef>

namespace duct::editor {
namespace {

[[nodiscard]] auto Color(const ui_theme::UiThemeSourceTokens& theme, ui_theme::UiColorRole role)
    -> const ui_theme::UiSrgb8Color& {
    return theme.colors[static_cast<std::size_t>(role)];
}

TEST(EditorUiPreviewTheme, UsesAnIndependentSurfaceRamp) {
    const auto productTheme = ui_theme::MakePreviewGraphiteSource();
    const auto previewTheme = MakeEditorUiPreviewThemeSource();

    EXPECT_EQ(Color(productTheme, ui_theme::UiColorRole::SurfaceToolbar).r, 0x18);
    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::SurfaceChrome).r, 0x12);
    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::SurfaceCanvas).r, 0x14);
    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::SurfacePanel).r, 0x20);
    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::SurfaceToolbar).r, 0x1C);
    EXPECT_EQ(Color(productTheme, ui_theme::UiColorRole::SurfaceRaised).r, 0x1F);
    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::SurfaceRaised).r, 0x26);
    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::SurfaceInset).r, 0x17);
    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::SurfaceActive).r, 0x22);
    EXPECT_EQ(Color(productTheme, ui_theme::UiColorRole::BorderStrong).r, 0x42);
    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::BorderStrong).r, 0x50);
}

TEST(EditorUiPreviewTheme, ThumbnailWellSitsAboveTheCardSurface) {
    const auto previewTheme = MakeEditorUiPreviewThemeSource();

    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::SurfaceThumbnail).r, 0x2E);
    EXPECT_GT(Color(previewTheme, ui_theme::UiColorRole::SurfaceThumbnail).r,
              Color(previewTheme, ui_theme::UiColorRole::SurfaceRaised).r);
}

TEST(EditorUiPreviewTheme, UsesReadableTextAndNeutralSelectionUnderTheProductAccent) {
    const auto productTheme = ui_theme::MakePreviewGraphiteSource();
    const auto previewTheme = MakeEditorUiPreviewThemeSource();

    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::TextPrimary).r, 0xD0);
    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::TextSecondary).r, 0xA8);
    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::TextDisabled).r, 0x78);
    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::Accent).r,
              Color(productTheme, ui_theme::UiColorRole::Accent).r);
    // Selection fills are neutral-cool: a dark orange fill reads as brown.
    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::SurfaceSelected).r, 0x33);
    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::SurfaceSelected).g, 0x38);
    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::SurfaceSelected).b, 0x3F);
    EXPECT_GT(Color(previewTheme, ui_theme::UiColorRole::SurfaceSelected).b,
              Color(previewTheme, ui_theme::UiColorRole::SurfaceSelected).r);
}

} // namespace
} // namespace duct::editor
