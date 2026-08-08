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
    DUCT_TRY_ASSIGN(auto tokens, ui_theme::ResolveThemeTokens(ui_theme::MakePreviewGraphiteSource(),
                                                              resolver, 1.0F));
    DUCT_TRY(store.Apply(tokens));
    return Result<ui_theme::UiThemeRuntimeTokens>::Ok(std::move(tokens));
}

TEST(EditorProductStyleSheet, CachesUntilThemeOrDpiGenerationChanges) {
    ui_theme::UiThemeRuntimeStore theme;
    CountingFontResolver resolver;
    auto runtime = BuildRuntimeTheme(theme, resolver);
    ASSERT_TRUE(runtime.IsOk()) << runtime.GetError().Message();
    EXPECT_EQ(theme.Revision(), 1U);
    resolver.requestCount = 0;
    resolver.requests.clear();

    EditorProductStyleSheet sheet;
    const EditorProductStyleSheetDesc desc{
        .theme = &theme,
        .fontResolver = &resolver,
        .dpiScale = 1.0F,
        .dpiGeneration = 11,
    };
    const auto first = sheet.Resolve(desc);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    EXPECT_EQ(resolver.requestCount, 5U);
    EXPECT_EQ(first.Unwrap().get().styleGeneration, 1U);
    ASSERT_EQ(resolver.requests.size(), 5U);
    EXPECT_EQ(resolver.requests[0].family, "Inter");
    EXPECT_EQ(resolver.requests[0].style, "Regular");
    EXPECT_FLOAT_EQ(resolver.requests[0].sizePx, 13.0F);
    EXPECT_FLOAT_EQ(resolver.requests[1].sizePx, 12.0F);
    EXPECT_EQ(resolver.requests[2].style, "SemiBold");
    EXPECT_FLOAT_EQ(resolver.requests[2].sizePx, 12.0F);
    EXPECT_FLOAT_EQ(resolver.requests[3].sizePx, 11.0F);
    EXPECT_FLOAT_EQ(resolver.requests[4].sizePx, 10.0F);

    const auto cached = sheet.Resolve(desc);
    ASSERT_TRUE(cached.IsOk()) << cached.GetError().Message();
    EXPECT_EQ(resolver.requestCount, 5U);
    EXPECT_EQ(cached.Unwrap().get().styleGeneration, 1U);

    auto changedTokens = std::move(runtime).Unwrap();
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
    EXPECT_EQ(resolver.requestCount, 10U);
    EXPECT_EQ(themeChanged.Unwrap().get().styleGeneration, 2U);

    auto dpiDesc = desc;
    dpiDesc.dpiGeneration = 12;
    const auto dpiChanged = sheet.Resolve(dpiDesc);
    ASSERT_TRUE(dpiChanged.IsOk()) << dpiChanged.GetError().Message();
    EXPECT_EQ(resolver.requestCount, 15U);
    EXPECT_EQ(dpiChanged.Unwrap().get().styleGeneration, 3U);
}

TEST(EditorProductStyleSheet, RejectsMissingThemeAndInvalidFontBindings) {
    CountingFontResolver resolver;
    EditorProductStyleSheet sheet;
    const auto missing = sheet.Resolve(EditorProductStyleSheetDesc{
        .fontResolver = &resolver,
        .dpiGeneration = 1,
    });
    ASSERT_TRUE(missing.IsErr());
    EXPECT_EQ(missing.GetError().Code(), ErrorCode::InvalidData);

    ui_theme::UiThemeRuntimeStore theme;
    auto runtime = BuildRuntimeTheme(theme, resolver);
    ASSERT_TRUE(runtime.IsOk()) << runtime.GetError().Message();
    resolver.returnInvalidBinding = true;
    const auto invalid = sheet.Resolve(EditorProductStyleSheetDesc{
        .theme = &theme,
        .fontResolver = &resolver,
        .dpiScale = 1.0F,
        .dpiGeneration = 1,
    });
    ASSERT_TRUE(invalid.IsErr());
    EXPECT_EQ(invalid.GetError().Code(), ErrorCode::InvalidData);
}

} // namespace
} // namespace duct::editor
