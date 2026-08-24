#include "engine/ui/editor_widgets/duct_dock_tab_style.h"

#include "engine/ui/ui_theme/ui_theme.h"

#include <gtest/gtest.h>

#include <cstddef>

namespace {

class FontResolver final : public duct::ui_theme::IUiFontResolver {
  public:
    auto ResolveFont(const duct::ui_theme::UiFontSpec& spec)
        -> duct::Result<duct::ui_theme::UiFontBinding> override {
        return duct::Result<duct::ui_theme::UiFontBinding>::Ok({
            .handle = {.slot = 1, .generation = 1},
            .sizePx = spec.sizePx,
        });
    }
};

} // namespace

TEST(DuctDockTabStyle, UsesTheNeutralWorkspaceBackdrop) {
    FontResolver fonts;
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
    ASSERT_TRUE(source.IsOk()) << source.GetError().Message();
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
    ASSERT_TRUE(tokens.IsOk()) << tokens.GetError().Message();

    const auto style = duct::editor_widgets::ResolveDuctDockTabStyle(tokens.Unwrap());

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_EQ(style.Unwrap().backdropRole, duct::ui_theme::UiColorRole::SurfaceCanvas);
}

TEST(DuctDockTabStyle, UsesBodyTypography) {
    FontResolver fonts;
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
    ASSERT_TRUE(source.IsOk()) << source.GetError().Message();
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
    ASSERT_TRUE(tokens.IsOk()) << tokens.GetError().Message();

    const auto style = duct::editor_widgets::ResolveDuctDockTabStyle(tokens.Unwrap());

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_FLOAT_EQ(style.Unwrap().font.sizePx, 11.0F);
}

TEST(DuctDockTabStyle, UsesCompactHeight) {
    FontResolver fonts;
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
    ASSERT_TRUE(source.IsOk()) << source.GetError().Message();
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
    ASSERT_TRUE(tokens.IsOk()) << tokens.GetError().Message();

    const auto style = duct::editor_widgets::ResolveDuctDockTabStyle(tokens.Unwrap());

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_FLOAT_EQ(style.Unwrap().tabHeight, 19.0F);
}

TEST(DuctDockTabStyle, UsesCompactIconSpacing) {
    FontResolver fonts;
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
    ASSERT_TRUE(source.IsOk()) << source.GetError().Message();
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
    ASSERT_TRUE(tokens.IsOk()) << tokens.GetError().Message();

    const auto style = duct::editor_widgets::ResolveDuctDockTabStyle(tokens.Unwrap());

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_FLOAT_EQ(style.Unwrap().iconSize, 11.0F);
    EXPECT_FLOAT_EQ(style.Unwrap().iconLabelGap, 4.0F);
}

TEST(DuctDockTabStyle, PreservesHorizontalContentPadding) {
    FontResolver fonts;
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
    ASSERT_TRUE(source.IsOk()) << source.GetError().Message();
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
    ASSERT_TRUE(tokens.IsOk()) << tokens.GetError().Message();

    const auto style = duct::editor_widgets::ResolveDuctDockTabStyle(tokens.Unwrap());

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_FLOAT_EQ(style.Unwrap().horizontalPadding, 8.0F);
}

TEST(DuctDockTabStyle, SeparatesAdjacentTabs) {
    FontResolver fonts;
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
    ASSERT_TRUE(source.IsOk()) << source.GetError().Message();
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
    ASSERT_TRUE(tokens.IsOk()) << tokens.GetError().Message();

    const auto style = duct::editor_widgets::ResolveDuctDockTabStyle(tokens.Unwrap());

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_FLOAT_EQ(style.Unwrap().interTabGap, 4.0F);
}

TEST(DuctDockTabStyle, UsesFourPixelRadius) {
    FontResolver fonts;
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
    ASSERT_TRUE(source.IsOk()) << source.GetError().Message();
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
    ASSERT_TRUE(tokens.IsOk()) << tokens.GetError().Message();

    const auto style = duct::editor_widgets::ResolveDuctDockTabStyle(tokens.Unwrap());

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_FLOAT_EQ(style.Unwrap().rounding, 4.0F);
}
