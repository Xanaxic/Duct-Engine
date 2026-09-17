#include "engine/ui/editor_widgets/duct_pane_tab_style.h"
#include "tests/shared/font_resolver_test_support.h"

#include "engine/ui/ui_theme/ui_theme.h"

#include <gtest/gtest.h>

#include <cstddef>

namespace {

using duct::tests::ui_theme::FontResolver;

} // namespace

TEST(DuctPaneTabStyle, UsesTheNeutralWorkspaceBackdrop) {
    FontResolver fonts;
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::ThemeId::EditorGraphite);
    ASSERT_TRUE(source.IsOk()) << source.GetError().Message();
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
    ASSERT_TRUE(tokens.IsOk()) << tokens.GetError().Message();

    const auto style = duct::editor_widgets::ResolvePaneTabStyle(tokens.Unwrap());

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_EQ(style.Unwrap().backdropRole, duct::ui_theme::ColorRole::SurfaceCanvas);
}

TEST(DuctPaneTabStyle, UsesBodyTypography) {
    FontResolver fonts;
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::ThemeId::EditorGraphite);
    ASSERT_TRUE(source.IsOk()) << source.GetError().Message();
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
    ASSERT_TRUE(tokens.IsOk()) << tokens.GetError().Message();

    const auto style = duct::editor_widgets::ResolvePaneTabStyle(tokens.Unwrap());

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_FLOAT_EQ(style.Unwrap().font.sizePx, 11.0F);
}

TEST(DuctPaneTabStyle, UsesCompactHeight) {
    FontResolver fonts;
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::ThemeId::EditorGraphite);
    ASSERT_TRUE(source.IsOk()) << source.GetError().Message();
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
    ASSERT_TRUE(tokens.IsOk()) << tokens.GetError().Message();

    const auto style = duct::editor_widgets::ResolvePaneTabStyle(tokens.Unwrap());

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_FLOAT_EQ(style.Unwrap().tabHeight, 19.0F);
}

TEST(DuctPaneTabStyle, UsesCompactIconSpacing) {
    FontResolver fonts;
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::ThemeId::EditorGraphite);
    ASSERT_TRUE(source.IsOk()) << source.GetError().Message();
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
    ASSERT_TRUE(tokens.IsOk()) << tokens.GetError().Message();

    const auto style = duct::editor_widgets::ResolvePaneTabStyle(tokens.Unwrap());

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_FLOAT_EQ(style.Unwrap().iconSize, 11.0F);
    EXPECT_FLOAT_EQ(style.Unwrap().iconLabelGap, 4.0F);
}

TEST(DuctPaneTabStyle, PreservesHorizontalContentPadding) {
    FontResolver fonts;
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::ThemeId::EditorGraphite);
    ASSERT_TRUE(source.IsOk()) << source.GetError().Message();
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
    ASSERT_TRUE(tokens.IsOk()) << tokens.GetError().Message();

    const auto style = duct::editor_widgets::ResolvePaneTabStyle(tokens.Unwrap());

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_FLOAT_EQ(style.Unwrap().horizontalPadding, 8.0F);
}

TEST(DuctPaneTabStyle, SeparatesAdjacentTabs) {
    FontResolver fonts;
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::ThemeId::EditorGraphite);
    ASSERT_TRUE(source.IsOk()) << source.GetError().Message();
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
    ASSERT_TRUE(tokens.IsOk()) << tokens.GetError().Message();

    const auto style = duct::editor_widgets::ResolvePaneTabStyle(tokens.Unwrap());

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_FLOAT_EQ(style.Unwrap().interTabGap, 4.0F);
}

TEST(DuctPaneTabStyle, UsesFourPixelRadius) {
    FontResolver fonts;
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::ThemeId::EditorGraphite);
    ASSERT_TRUE(source.IsOk()) << source.GetError().Message();
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
    ASSERT_TRUE(tokens.IsOk()) << tokens.GetError().Message();

    const auto style = duct::editor_widgets::ResolvePaneTabStyle(tokens.Unwrap());

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_FLOAT_EQ(style.Unwrap().rounding, 4.0F);
}
