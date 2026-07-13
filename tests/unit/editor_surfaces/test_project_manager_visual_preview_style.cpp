#include "engine/ui/editor_surfaces/project_manager_visual_preview_runtime.h"
#include "engine/ui/editor_surfaces/project_manager_visual_preview_style.h"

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

[[nodiscard]] auto ApplyPreviewGraphite(duct::ui_theme::UiThemeRuntimeStore& store)
    -> duct::Result<void> {
    FontResolver fonts;
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::PreviewGraphite);
    if (source.IsErr()) {
        return duct::Result<void>::Err(std::move(source).TakeError());
    }
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F);
    if (tokens.IsErr()) {
        return duct::Result<void>::Err(std::move(tokens).TakeError());
    }
    return store.Apply(tokens.Unwrap());
}

} // namespace

TEST(ProjectManagerVisualPreviewStyle, EmptyThemeReturnsErr) {
    duct::ui_theme::UiThemeRuntimeStore theme;

    auto colors = duct::editor::ResolveProjectManagerVisualPreviewColors(theme);

    ASSERT_TRUE(colors.IsErr());
    EXPECT_EQ(colors.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerVisualPreviewStyle, ResolvesPreviewGraphiteSemanticColors) {
    duct::ui_theme::UiThemeRuntimeStore theme;
    auto applied = ApplyPreviewGraphite(theme);
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();

    auto colors = duct::editor::ResolveProjectManagerVisualPreviewColors(theme);

    ASSERT_TRUE(colors.IsOk()) << colors.GetError().Message();
    EXPECT_NE(colors.Unwrap().canvas, 0U);
    EXPECT_NE(colors.Unwrap().modal, 0U);
    EXPECT_NE(colors.Unwrap().danger, 0U);
    EXPECT_NE(colors.Unwrap().tagSuccessText, 0U);
    EXPECT_NE(colors.Unwrap().scrollbarGrab, 0U);
    EXPECT_NE(colors.Unwrap().toggleOnFill, 0U);
}

TEST(ProjectManagerVisualPreviewRuntime, RejectsInvalidDpiScale) {
    FontResolver fonts;

    auto resolved = duct::editor::ResolveProjectManagerVisualPreviewFonts(fonts, 0.0F);

    ASSERT_TRUE(resolved.IsErr());
    EXPECT_EQ(resolved.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerVisualPreviewRuntime, ResolvesScaledFontBindings) {
    FontResolver fonts;

    auto resolved = duct::editor::ResolveProjectManagerVisualPreviewFonts(fonts, 1.5F);

    ASSERT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
    EXPECT_TRUE(resolved.Unwrap().heading.handle.IsValid());
    EXPECT_TRUE(resolved.Unwrap().ui.handle.IsValid());
    EXPECT_TRUE(resolved.Unwrap().small.handle.IsValid());
    EXPECT_FLOAT_EQ(resolved.Unwrap().heading.sizePx, 36.0F);
    EXPECT_FLOAT_EQ(resolved.Unwrap().ui.sizePx, 28.5F);
    EXPECT_FLOAT_EQ(resolved.Unwrap().small.sizePx, 21.0F);
}
