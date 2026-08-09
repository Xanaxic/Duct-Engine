#include "editor-app/app/product/editor_product_style_sheet.h"

#include "engine/core/error/result_macros.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

namespace duct::editor {
namespace {

class CountingFontResolver final : public ui_theme::IUiFontResolver {
  public:
    bool returnInvalidBinding = false;
    std::uint32_t requestCount = 0;
    std::vector<ui_theme::UiFontSpec> requests;

    auto ResolveFont(const ui_theme::UiFontSpec& spec) -> Result<ui_theme::UiFontBinding> override {
        ++requestCount;
        requests.push_back(spec);
        if (returnInvalidBinding) {
            return Result<ui_theme::UiFontBinding>::Ok({});
        }
        return Result<ui_theme::UiFontBinding>::Ok(ui_theme::UiFontBinding{
            .handle = ui_theme::UiFontHandle{.slot = requestCount, .generation = 1},
            .sizePx = spec.sizePx,
        });
    }
};

[[nodiscard]] auto BuildRuntimeTheme(ui_theme::UiThemeRuntimeStore& store,
                                     CountingFontResolver& resolver)
    -> Result<ui_theme::UiThemeRuntimeTokens> {
    DUCT_TRY_ASSIGN(auto tokens, ui_theme::ResolveThemeTokens(ui_theme::MakeEditorGraphiteSource(),
                                                              resolver, 1.0F, 1.0F));
    DUCT_TRY(store.Apply(tokens));
    return Result<ui_theme::UiThemeRuntimeTokens>::Ok(std::move(tokens));
}

TEST(EditorProductStyleSheet, ProjectsOnlyThemeOwnedBindingsAndCachesByGeneration) {
    ui_theme::UiThemeRuntimeStore theme;
    CountingFontResolver resolver;
    auto runtime = BuildRuntimeTheme(theme, resolver);
    ASSERT_TRUE(runtime.IsOk()) << runtime.GetError().Message();
    EXPECT_EQ(theme.Revision(), 1U);
    const auto fontRequestsAfterThemeResolve = resolver.requestCount;

    EditorProductStyleSheet sheet;
    const EditorProductStyleSheetDesc desc{
        .theme = &theme,
        .scale = {.framebufferScale = 1.0F, .userScale = 1.0F, .fontRasterScale = 1.0F},
        .dpiGeneration = 11,
    };
    const auto first = sheet.Resolve(desc);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    EXPECT_EQ(resolver.requestCount, fontRequestsAfterThemeResolve);
    EXPECT_EQ(first.Unwrap().get().styleGeneration, 1U);
    const auto expectedChrome =
        runtime.Unwrap().fonts[static_cast<std::size_t>(ui_theme::UiFontRole::ChromeTitle)];
    EXPECT_EQ(first.Unwrap().get().typography.chromeTitle.handle, expectedChrome.handle);
    EXPECT_FLOAT_EQ(first.Unwrap().get().typography.chromeTitle.sizePx, expectedChrome.sizePx);

    const auto cached = sheet.Resolve(desc);
    ASSERT_TRUE(cached.IsOk()) << cached.GetError().Message();
    EXPECT_EQ(resolver.requestCount, fontRequestsAfterThemeResolve);
    EXPECT_EQ(cached.Unwrap().get().styleGeneration, 1U);

    auto changedTokens = runtime.Unwrap();
    theme.Reset();
    EXPECT_EQ(theme.Revision(), 1U);
    const auto resetTheme = sheet.Resolve(desc);
    ASSERT_TRUE(resetTheme.IsErr());
    EXPECT_EQ(resetTheme.GetError().Code(), ErrorCode::InvalidData);

    changedTokens.colors[static_cast<std::size_t>(ui_theme::UiColorRole::SurfaceCanvas)].x +=
        0.001F;
    ASSERT_TRUE(theme.Apply(changedTokens).IsOk());
    EXPECT_EQ(theme.Revision(), 2U);
    const auto themeChanged = sheet.Resolve(desc);
    ASSERT_TRUE(themeChanged.IsOk()) << themeChanged.GetError().Message();
    EXPECT_EQ(resolver.requestCount, fontRequestsAfterThemeResolve);
    EXPECT_EQ(themeChanged.Unwrap().get().styleGeneration, 2U);

    auto dpiDesc = desc;
    dpiDesc.dpiGeneration = 12;
    const auto dpiChanged = sheet.Resolve(dpiDesc);
    ASSERT_TRUE(dpiChanged.IsOk()) << dpiChanged.GetError().Message();
    EXPECT_EQ(resolver.requestCount, fontRequestsAfterThemeResolve);
    EXPECT_EQ(dpiChanged.Unwrap().get().styleGeneration, 3U);
}

TEST(EditorProductStyleSheet, RejectsMissingThemeAndInvalidScaleEnvironment) {
    CountingFontResolver resolver;
    EditorProductStyleSheet sheet;
    const auto missing = sheet.Resolve(EditorProductStyleSheetDesc{
        .dpiGeneration = 1,
    });
    ASSERT_TRUE(missing.IsErr());
    EXPECT_EQ(missing.GetError().Code(), ErrorCode::InvalidData);

    ui_theme::UiThemeRuntimeStore theme;
    auto runtime = BuildRuntimeTheme(theme, resolver);
    ASSERT_TRUE(runtime.IsOk()) << runtime.GetError().Message();
    const auto invalid = sheet.Resolve(EditorProductStyleSheetDesc{
        .theme = &theme,
        .scale = {.framebufferScale = 1.0F, .userScale = 1.0F, .fontRasterScale = 2.0F},
        .dpiGeneration = 1,
    });
    ASSERT_TRUE(invalid.IsErr());
    EXPECT_EQ(invalid.GetError().Code(), ErrorCode::InvalidData);
}

} // namespace
} // namespace duct::editor
