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

TEST(DuctDockTabStyle, UsesNeutralDuctRolesWithoutAnAccentRail) {
    FontResolver fonts;
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
    ASSERT_TRUE(source.IsOk()) << source.GetError().Message();
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
    ASSERT_TRUE(tokens.IsOk()) << tokens.GetError().Message();

    const auto style = duct::editor_widgets::ResolveDuctDockTabStyle(tokens.Unwrap());

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_EQ(style.Unwrap().backdropRole, duct::ui_theme::UiColorRole::SurfaceCanvas);
    EXPECT_EQ(style.Unwrap().inactiveRole, duct::ui_theme::UiColorRole::TabInactive);
    EXPECT_EQ(style.Unwrap().hoveredRole, duct::ui_theme::UiColorRole::SurfaceRaisedHover);
    EXPECT_EQ(style.Unwrap().selectedRole, duct::ui_theme::UiColorRole::SurfaceSelected);
    EXPECT_EQ(style.Unwrap().separatorRole, duct::ui_theme::UiColorRole::SurfaceCanvas);
    EXPECT_EQ(style.Unwrap().iconTintRole, duct::ui_theme::UiColorRole::TextSecondary);
    EXPECT_FLOAT_EQ(style.Unwrap().selectedRailThickness, 0.0F);
    EXPECT_EQ(style.Unwrap().font.handle.slot, 1U);
    EXPECT_FLOAT_EQ(style.Unwrap().iconSize, style.Unwrap().font.sizePx);
    EXPECT_GT(style.Unwrap().tabHeight, style.Unwrap().font.sizePx);
}

TEST(DuctDockTabStyle, SingleTabKeepsAFullHeightDragTarget) {
    const auto layout = duct::editor_widgets::BuildDuctDockTabStripLayout({
        .stripRect = {.min = {.x = 10.0F, .y = 20.0F}, .max = {.x = 310.0F, .y = 50.0F}},
        .tabCount = 1,
    });

    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    EXPECT_TRUE(layout.Unwrap().singleTab);
    EXPECT_FLOAT_EQ(layout.Unwrap().dragTargetRect.Width(), 300.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().dragTargetRect.Height(), 30.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().dragTargetRect.min.x, 10.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().dragTargetRect.max.y, 50.0F);
}

TEST(DuctDockTabStyle, RejectsAnEmptyTabStrip) {
    const auto layout = duct::editor_widgets::BuildDuctDockTabStripLayout({
        .stripRect = {.min = {.x = 0.0F, .y = 0.0F}, .max = {.x = 200.0F, .y = 30.0F}},
        .tabCount = 0,
    });

    EXPECT_TRUE(layout.IsErr());
    EXPECT_EQ(layout.GetError().Code(), duct::ErrorCode::InvalidData);
}
