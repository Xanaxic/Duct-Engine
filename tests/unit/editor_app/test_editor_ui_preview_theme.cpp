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
    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::SurfaceChrome).r, 0x17);
    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::SurfaceCanvas).r, 0x14);
    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::SurfacePanel).r, 0x1E);
    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::SurfaceToolbar).r, 0x1C);
    EXPECT_EQ(Color(productTheme, ui_theme::UiColorRole::SurfaceRaised).r, 0x1F);
    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::SurfaceRaised).r, 0x26);
    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::SurfaceInset).r, 0x0F);
    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::SurfaceActive).r, 0x22);
    EXPECT_EQ(Color(productTheme, ui_theme::UiColorRole::BorderStrong).r, 0x42);
    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::BorderStrong).r, 0x50);
}

TEST(EditorUiPreviewTheme, UsesReadableTextHierarchyAndPreservesAccentTokens) {
    const auto productTheme = ui_theme::MakePreviewGraphiteSource();
    const auto previewTheme = MakeEditorUiPreviewThemeSource();

    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::TextPrimary).r, 0xC8);
    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::TextSecondary).r, 0x98);
    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::TextDisabled).r, 0x68);
    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::Accent).r,
              Color(productTheme, ui_theme::UiColorRole::Accent).r);
    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::Accent).g,
              Color(productTheme, ui_theme::UiColorRole::Accent).g);
    EXPECT_EQ(Color(previewTheme, ui_theme::UiColorRole::Accent).b,
              Color(productTheme, ui_theme::UiColorRole::Accent).b);
}

} // namespace
} // namespace duct::editor
