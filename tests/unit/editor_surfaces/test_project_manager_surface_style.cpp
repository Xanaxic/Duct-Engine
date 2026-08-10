#include "engine/ui/editor_surfaces/project_manager_surface_runtime.h"
#include "engine/ui/editor_surfaces/project_manager_surface_style.h"

#include <gtest/gtest.h>

#include <string>

namespace {

class FontResolver final : public duct::ui_theme::IUiFontResolver {
  public:
    auto ResolveFont(const duct::ui_theme::UiFontSpec& spec)
        -> duct::Result<duct::ui_theme::UiFontBinding> override {
        if (spec.family.empty() || spec.style.empty() || spec.sizePx <= 0.0F) {
            return duct::Result<duct::ui_theme::UiFontBinding>::Err(
                duct::ErrorCode::InvalidData, "FontResolver: invalid font spec",
                duct::ErrorSubsystem::Editor);
        }
        return duct::Result<duct::ui_theme::UiFontBinding>::Ok(duct::ui_theme::UiFontBinding{
            .handle = duct::ui_theme::UiFontHandle{.slot = 1, .generation = 1},
            .sizePx = spec.sizePx});
    }
};

[[nodiscard]] auto ApplyEditorGraphite(duct::ui_theme::UiThemeRuntimeStore& store)
    -> duct::Result<void> {
    FontResolver fonts;
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
    if (source.IsErr()) {
        return duct::Result<void>::Err(std::move(source).TakeError());
    }
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
    if (tokens.IsErr()) {
        return duct::Result<void>::Err(std::move(tokens).TakeError());
    }
    return store.Apply(tokens.Unwrap());
}

} // namespace

TEST(ProjectManagerSurfaceStyle, EmptyThemeReturnsErr) {
    duct::ui_theme::UiThemeRuntimeStore theme;

    auto colors = duct::editor::ResolveProjectManagerSurfaceColors(theme);

    ASSERT_TRUE(colors.IsErr());
    EXPECT_EQ(colors.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerSurfaceStyle, ResolvesEditorGraphiteSemanticColors) {
    duct::ui_theme::UiThemeRuntimeStore theme;
    auto applied = ApplyEditorGraphite(theme);
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();

    auto colors = duct::editor::ResolveProjectManagerSurfaceColors(theme);

    ASSERT_TRUE(colors.IsOk()) << colors.GetError().Message();
    EXPECT_NE(colors.Unwrap().canvas, 0U);
    EXPECT_EQ(colors.Unwrap().canvas, colors.Unwrap().toolbar);
    EXPECT_NE(colors.Unwrap().canvas, colors.Unwrap().panel);
    EXPECT_EQ(colors.Unwrap().control, colors.Unwrap().card);
    EXPECT_NE(colors.Unwrap().control, colors.Unwrap().modal);
    EXPECT_NE(colors.Unwrap().control, colors.Unwrap().accent);
    EXPECT_NE(colors.Unwrap().modal, 0U);
    EXPECT_NE(colors.Unwrap().dangerHover, 0U);
    EXPECT_NE(colors.Unwrap().tagSuccessText, 0U);
    EXPECT_NE(colors.Unwrap().scrollbarGrab, 0U);
    EXPECT_NE(colors.Unwrap().toggleOnFill, 0U);
}

TEST(ProjectManagerSurfaceRuntime, RejectsEmptyTheme) {
    duct::ui_theme::UiThemeRuntimeStore theme;

    auto resolved = duct::editor::ResolveProjectManagerSurfaceFonts(theme);

    ASSERT_TRUE(resolved.IsErr());
    EXPECT_EQ(resolved.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerSurfaceRuntime, BorrowsExactThemeRoleBindings) {
    duct::ui_theme::UiThemeRuntimeStore theme;
    auto applied = ApplyEditorGraphite(theme);
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();

    auto resolved = duct::editor::ResolveProjectManagerSurfaceFonts(theme);

    ASSERT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
    auto heading = duct::ui_theme::TryFont(theme, duct::ui_theme::UiFontRole::Heading);
    auto ui = duct::ui_theme::TryFont(theme, duct::ui_theme::UiFontRole::Ui);
    auto small = duct::ui_theme::TryFont(theme, duct::ui_theme::UiFontRole::Small);
    auto mono = duct::ui_theme::TryFont(theme, duct::ui_theme::UiFontRole::Mono);
    ASSERT_TRUE(heading.IsOk());
    ASSERT_TRUE(ui.IsOk());
    ASSERT_TRUE(small.IsOk());
    ASSERT_TRUE(mono.IsOk());
    EXPECT_EQ(resolved.Unwrap().heading.handle, heading.Unwrap().handle);
    EXPECT_FLOAT_EQ(resolved.Unwrap().heading.sizePx, heading.Unwrap().sizePx);
    EXPECT_EQ(resolved.Unwrap().ui.handle, ui.Unwrap().handle);
    EXPECT_FLOAT_EQ(resolved.Unwrap().ui.sizePx, ui.Unwrap().sizePx);
    EXPECT_EQ(resolved.Unwrap().small.handle, small.Unwrap().handle);
    EXPECT_FLOAT_EQ(resolved.Unwrap().small.sizePx, small.Unwrap().sizePx);
    EXPECT_EQ(resolved.Unwrap().mono.handle, mono.Unwrap().handle);
    EXPECT_FLOAT_EQ(resolved.Unwrap().mono.sizePx, mono.Unwrap().sizePx);
}
