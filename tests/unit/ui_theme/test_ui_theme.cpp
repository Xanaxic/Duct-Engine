#include "engine/platform/window_chrome.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace {

using duct::ui_theme::IUiFontResolver;
using duct::ui_theme::MakeEditorGraphiteSource;
using duct::ui_theme::MakeLinearColorFromSrgb8;
using duct::ui_theme::MakeThemeSource;
using duct::ui_theme::ResolveThemeTokens;
using duct::ui_theme::Srgb8ChannelToLinear;
using duct::ui_theme::TryColor;
using duct::ui_theme::TryFont;
using duct::ui_theme::TryMetric;
using duct::ui_theme::UiColorRole;
using duct::ui_theme::UiFontBinding;
using duct::ui_theme::UiFontHandle;
using duct::ui_theme::UiFontRole;
using duct::ui_theme::UiMetricRole;
using duct::ui_theme::UiThemeId;
using duct::ui_theme::UiThemeRuntimeStore;
using duct::ui_theme::UiThemeSourceTokens;

class RecordingFontResolver final : public IUiFontResolver {
  public:
    std::vector<duct::ui_theme::UiFontSpec> requests;
    bool fail = false;

    auto ResolveFont(const duct::ui_theme::UiFontSpec& spec)
        -> duct::Result<UiFontBinding> override {
        requests.push_back(spec);
        if (fail) {
            return duct::Result<UiFontBinding>::Err(duct::ErrorCode::ResourceNotFound,
                                                    "font is not registered",
                                                    duct::ErrorSubsystem::Editor);
        }
        return duct::Result<UiFontBinding>::Ok(UiFontBinding{
            UiFontHandle{.slot = static_cast<std::uint32_t>(requests.size()), .generation = 1},
            spec.sizePx});
    }
};

TEST(UiTheme, EditorSourceUsesTheFormalSurfaceRamp) {
    const UiThemeSourceTokens source = MakeEditorGraphiteSource();

    EXPECT_EQ(source.colors[static_cast<std::size_t>(UiColorRole::SurfaceChrome)].r, 0x12);
    EXPECT_EQ(source.colors[static_cast<std::size_t>(UiColorRole::SurfaceCanvas)].r, 0x14);
    EXPECT_EQ(source.colors[static_cast<std::size_t>(UiColorRole::SurfacePanel)].r, 0x20);
    EXPECT_EQ(source.colors[static_cast<std::size_t>(UiColorRole::SurfaceToolbar)].r, 0x1C);
    EXPECT_EQ(source.colors[static_cast<std::size_t>(UiColorRole::SurfaceRaised)].r, 0x26);
    EXPECT_EQ(source.colors[static_cast<std::size_t>(UiColorRole::SurfaceRaisedHover)].r, 0x34);
    EXPECT_EQ(source.colors[static_cast<std::size_t>(UiColorRole::SurfaceControlHover)].r, 0x2A);
    EXPECT_EQ(source.colors[static_cast<std::size_t>(UiColorRole::SurfaceThumbnail)].r, 0x2E);
    EXPECT_EQ(source.colors[static_cast<std::size_t>(UiColorRole::SurfaceModal)].r, 0x20);
    EXPECT_EQ(source.colors[static_cast<std::size_t>(UiColorRole::Danger)].r, 0x7E);
    EXPECT_EQ(source.colors[static_cast<std::size_t>(UiColorRole::TagInfoText)].b, 0xE6);
    EXPECT_FLOAT_EQ(source.colors[static_cast<std::size_t>(UiColorRole::OverlayDim)].a, 0.588F);
    EXPECT_FLOAT_EQ(source.metrics[static_cast<std::size_t>(UiMetricRole::ControlHeight)], 32.0F);
    EXPECT_EQ(source.fonts[static_cast<std::size_t>(UiFontRole::Ui)].family, "Inter");
    EXPECT_FLOAT_EQ(source.fonts[static_cast<std::size_t>(UiFontRole::Ui)].sizePx, 19.0F);
    EXPECT_FLOAT_EQ(source.fonts[static_cast<std::size_t>(UiFontRole::ResizePresentation)].sizePx,
                    duct::platform::kInteractiveResizeLabelLogicalSize);
}

TEST(UiTheme, EditorSourceKeepsSelectionAndScrollbarsNeutral) {
    const UiThemeSourceTokens source = MakeEditorGraphiteSource();
    const auto selected = source.colors[static_cast<std::size_t>(UiColorRole::SurfaceSelected)];
    const auto scrollbarBackground =
        source.colors[static_cast<std::size_t>(UiColorRole::ScrollbarBackground)];
    const auto scrollbar = source.colors[static_cast<std::size_t>(UiColorRole::ScrollbarGrab)];
    const auto scrollbarHovered =
        source.colors[static_cast<std::size_t>(UiColorRole::ScrollbarGrabHovered)];

    EXPECT_EQ(selected.r, 0x33);
    EXPECT_EQ(selected.g, 0x38);
    EXPECT_EQ(selected.b, 0x3F);
    EXPECT_EQ(scrollbarBackground.r, 0x0C);
    EXPECT_EQ(scrollbarBackground.r, scrollbarBackground.g);
    EXPECT_EQ(scrollbarBackground.g, scrollbarBackground.b);
    EXPECT_EQ(scrollbar.r, scrollbar.g);
    EXPECT_EQ(scrollbar.g, scrollbar.b);
    EXPECT_EQ(scrollbarHovered.r, scrollbarHovered.g);
    EXPECT_EQ(scrollbarHovered.g, scrollbarHovered.b);
}

TEST(UiTheme, SourceFactoryRejectsUnknownThemeWithoutFallback) {
    const auto result = MakeThemeSource(static_cast<UiThemeId>(99));
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(UiTheme, ResolvingConvertsSrgbOnceAndScalesGeometry) {
    RecordingFontResolver resolver;
    const auto source = MakeEditorGraphiteSource();
    const auto result = ResolveThemeTokens(source, resolver, 2.0F, 2.0F);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& runtime = result.Unwrap();

    const auto expected = MakeLinearColorFromSrgb8(0x26, 0x26, 0x26);
    EXPECT_FLOAT_EQ(runtime.colors[static_cast<std::size_t>(UiColorRole::SurfaceRaised)].x,
                    expected.x);
    EXPECT_FLOAT_EQ(runtime.colors[static_cast<std::size_t>(UiColorRole::SurfaceRaised)].w,
                    expected.w);
    EXPECT_FLOAT_EQ(runtime.metrics[static_cast<std::size_t>(UiMetricRole::ControlHeight)], 64.0F);
    ASSERT_EQ(resolver.requests.size(), duct::ui_theme::kUiFontRoleCount);
    EXPECT_FLOAT_EQ(resolver.requests.front().sizePx, 56.0F);
    EXPECT_FLOAT_EQ(runtime.fonts[static_cast<std::size_t>(UiFontRole::Small)].sizePx, 28.0F);
}

TEST(UiTheme, FramebufferScaleDoesNotChangeLogicalFontRequests) {
    RecordingFontResolver resolver;
    const auto source = MakeEditorGraphiteSource();
    const auto result = ResolveThemeTokens(source, resolver, 1.0F, 2.0F);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();

    const auto& runtime = result.Unwrap();
    EXPECT_FLOAT_EQ(runtime.metrics[static_cast<std::size_t>(UiMetricRole::ControlHeight)], 32.0F);
    EXPECT_FLOAT_EQ(resolver.requests[static_cast<std::size_t>(UiFontRole::Ui)].sizePx, 19.0F);
    EXPECT_FLOAT_EQ(runtime.fonts[static_cast<std::size_t>(UiFontRole::Ui)].sizePx, 19.0F);
}

TEST(UiTheme, ResolverFailureIsPropagatedAndInvalidBindingIsRejected) {
    RecordingFontResolver failing;
    failing.fail = true;
    const auto source = MakeEditorGraphiteSource();
    const auto failed = ResolveThemeTokens(source, failing, 1.0F, 1.0F);
    ASSERT_TRUE(failed.IsErr());
    EXPECT_EQ(failed.GetError().Code(), duct::ErrorCode::ResourceNotFound);

    class InvalidResolver final : public IUiFontResolver {
      public:
        auto ResolveFont(const duct::ui_theme::UiFontSpec&)
            -> duct::Result<UiFontBinding> override {
            return duct::Result<UiFontBinding>::Ok(UiFontBinding{});
        }
    } invalid;
    const auto invalidResult = ResolveThemeTokens(source, invalid, 1.0F, 1.0F);
    ASSERT_TRUE(invalidResult.IsErr());
    EXPECT_EQ(invalidResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(UiTheme, RuntimeStoreRequiresAppliedThemeAndExposesTypedLookups) {
    UiThemeRuntimeStore store;
    EXPECT_EQ(TryColor(store, UiColorRole::SurfaceCanvas).GetError().Code(),
              duct::ErrorCode::InvalidData);

    RecordingFontResolver resolver;
    const auto resolved = ResolveThemeTokens(MakeEditorGraphiteSource(), resolver, 1.0F, 1.0F);
    ASSERT_TRUE(resolved.IsOk());
    ASSERT_TRUE(store.Apply(resolved.Unwrap()).IsOk());

    const auto color = TryColor(store, UiColorRole::SurfaceCanvas);
    ASSERT_TRUE(color.IsOk());
    EXPECT_FLOAT_EQ(color.Unwrap().x, Srgb8ChannelToLinear(0x14));
    const auto metric = TryMetric(store, UiMetricRole::BorderWidth);
    ASSERT_TRUE(metric.IsOk());
    EXPECT_FLOAT_EQ(metric.Unwrap(), 1.0F);
    const auto font = TryFont(store, UiFontRole::Heading);
    ASSERT_TRUE(font.IsOk());
    EXPECT_TRUE(font.Unwrap().handle.IsValid());

    store.Reset();
    EXPECT_EQ(TryFont(store, UiFontRole::Heading).GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(UiTheme, ColorRoundTripPreservesSrgbAuthoringChannels) {
    const auto linear = MakeLinearColorFromSrgb8(0x13, 0x42, 0xE0, 0.68F);
    const auto restored = duct::ui_theme::LinearColorToSrgb8(linear);
    EXPECT_EQ(restored.r, 0x13);
    EXPECT_EQ(restored.g, 0x42);
    EXPECT_EQ(restored.b, 0xE0);
    EXPECT_FLOAT_EQ(restored.a, 0.68F);
    EXPECT_TRUE(std::isfinite(linear.x));
}

} // namespace
