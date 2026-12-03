#include "engine/platform/window_chrome.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace {

using duct::ui_theme::ColorRole;
using duct::ui_theme::FontBinding;
using duct::ui_theme::FontHandle;
using duct::ui_theme::FontRole;
using duct::ui_theme::IFontResolver;
using duct::ui_theme::MakeEditorGraphiteSource;
using duct::ui_theme::MakeLinearColorFromSrgb8;
using duct::ui_theme::MakeThemeSource;
using duct::ui_theme::MetricRole;
using duct::ui_theme::ResolveThemeTokens;
using duct::ui_theme::RuntimeStore;
using duct::ui_theme::SourceTokens;
using duct::ui_theme::Srgb8ChannelToLinear;
using duct::ui_theme::ThemeId;
using duct::ui_theme::TryColor;
using duct::ui_theme::TryFont;
using duct::ui_theme::TryMetric;

class RecordingFontResolver final : public IFontResolver {
  public:
    std::vector<duct::ui_theme::FontSpec> requests;
    bool fail = false;

    auto ResolveFont(const duct::ui_theme::FontSpec& spec) -> duct::Result<FontBinding> override {
        requests.push_back(spec);
        if (fail) {
            return duct::Result<FontBinding>::Err(duct::ErrorCode::ResourceNotFound,
                                                  "font is not registered",
                                                  duct::ErrorSubsystem::Editor);
        }
        return duct::Result<FontBinding>::Ok(FontBinding{
            FontHandle{.slot = static_cast<std::uint32_t>(requests.size()), .generation = 1},
            spec.sizePx});
    }
};

TEST(UiTheme, EditorMinusResolvesInThemeAndBothIconAtlases) {
    using namespace duct::ui_theme;
    using namespace duct::ui_runtime;
    const auto role = EditorIconRole::EditorMinus;
    const auto info = std::ranges::find(kEditorIconRoles, role, &EditorIconRoleInfo::role);
    ASSERT_NE(info, kEditorIconRoles.end());
    EXPECT_EQ(info->displayName, "Editor Minus");
    for (const float scale : {1.0F, 2.0F}) {
        const auto entry =
            std::ranges::find_if(kGeneratedEditorIconManifestEntries, [&](const auto& candidate) {
                return candidate.role == role && candidate.scale == scale;
            });
        ASSERT_NE(entry, kGeneratedEditorIconManifestEntries.end());
        EXPECT_EQ(entry->rect.width, scale == 1.0F ? 20U : 40U);
        EXPECT_EQ(entry->rect.height, entry->rect.width);
    }
}

TEST(UiTheme, EditorSourceUsesTheFormalSurfaceRamp) {
    const SourceTokens source = MakeEditorGraphiteSource();
    const auto wireframe = source.colors[static_cast<std::size_t>(ColorRole::ViewportWireframe)];
    EXPECT_EQ(wireframe.r, 0xB0);
    EXPECT_EQ(wireframe.g, 0xB0);
    EXPECT_EQ(wireframe.b, 0xB0);
    EXPECT_FLOAT_EQ(wireframe.a, 1.0F);

    EXPECT_EQ(source.colors[static_cast<std::size_t>(ColorRole::SurfaceChrome)].r, 0x12);
    EXPECT_EQ(source.colors[static_cast<std::size_t>(ColorRole::SurfaceCanvas)].r, 0x14);
    EXPECT_EQ(source.colors[static_cast<std::size_t>(ColorRole::SurfacePanel)].r, 0x20);
    EXPECT_EQ(source.colors[static_cast<std::size_t>(ColorRole::SurfaceToolbar)].r, 0x1C);
    EXPECT_EQ(source.colors[static_cast<std::size_t>(ColorRole::SurfaceRaised)].r, 0x26);
    EXPECT_EQ(source.colors[static_cast<std::size_t>(ColorRole::SurfaceRaisedHover)].r, 0x34);
    EXPECT_EQ(source.colors[static_cast<std::size_t>(ColorRole::SurfaceControlHover)].r, 0x2A);
    EXPECT_EQ(source.colors[static_cast<std::size_t>(ColorRole::SurfaceThumbnail)].r, 0x2E);
    EXPECT_EQ(source.colors[static_cast<std::size_t>(ColorRole::SurfaceModal)].r, 0x20);
    EXPECT_EQ(source.colors[static_cast<std::size_t>(ColorRole::Danger)].r, 0x7E);
    EXPECT_EQ(source.colors[static_cast<std::size_t>(ColorRole::TagInfoText)].b, 0xE6);
    EXPECT_FLOAT_EQ(source.colors[static_cast<std::size_t>(ColorRole::OverlayDim)].a, 0.588F);
    EXPECT_FLOAT_EQ(source.metrics[static_cast<std::size_t>(MetricRole::ControlHeight)], 32.0F);
    EXPECT_EQ(source.fonts[static_cast<std::size_t>(FontRole::Ui)].family, "Inter");
    EXPECT_FLOAT_EQ(source.fonts[static_cast<std::size_t>(FontRole::Ui)].sizePx, 19.0F);
    EXPECT_FLOAT_EQ(source.fonts[static_cast<std::size_t>(FontRole::ResizePresentation)].sizePx,
                    duct::platform::kInteractiveResizeLabelLogicalSize);
}

TEST(UiTheme, EditorSourceOwnsGizmoAxisColors) {
    const SourceTokens source = MakeEditorGraphiteSource();
    const auto accent = source.colors[static_cast<std::size_t>(ColorRole::Accent)];
    const auto gizmoX = source.colors[static_cast<std::size_t>(ColorRole::GizmoX)];
    const auto gizmoY = source.colors[static_cast<std::size_t>(ColorRole::GizmoY)];
    const auto gizmoZ = source.colors[static_cast<std::size_t>(ColorRole::GizmoZ)];
    EXPECT_EQ(gizmoX.r, accent.r);
    EXPECT_EQ(gizmoX.g, accent.g);
    EXPECT_EQ(gizmoX.b, accent.b);
    EXPECT_FLOAT_EQ(gizmoX.a, accent.a);
    EXPECT_EQ(gizmoY.r, 104);
    EXPECT_EQ(gizmoY.g, 160);
    EXPECT_EQ(gizmoY.b, 108);
    EXPECT_EQ(gizmoZ.r, 98);
    EXPECT_EQ(gizmoZ.g, 130);
    EXPECT_EQ(gizmoZ.b, 186);
}

TEST(UiTheme, EditorSourceKeepsSelectionAndScrollbarsNeutral) {
    const SourceTokens source = MakeEditorGraphiteSource();
    const auto selected = source.colors[static_cast<std::size_t>(ColorRole::SurfaceSelected)];
    const auto scrollbarBackground =
        source.colors[static_cast<std::size_t>(ColorRole::ScrollbarBackground)];
    const auto scrollbar = source.colors[static_cast<std::size_t>(ColorRole::ScrollbarGrab)];
    const auto scrollbarHovered =
        source.colors[static_cast<std::size_t>(ColorRole::ScrollbarGrabHovered)];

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
    const auto result = MakeThemeSource(static_cast<ThemeId>(99));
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
    EXPECT_FLOAT_EQ(runtime.colors[static_cast<std::size_t>(ColorRole::SurfaceRaised)].x,
                    expected.x);
    EXPECT_FLOAT_EQ(runtime.colors[static_cast<std::size_t>(ColorRole::SurfaceRaised)].w,
                    expected.w);
    EXPECT_FLOAT_EQ(runtime.metrics[static_cast<std::size_t>(MetricRole::ControlHeight)], 64.0F);
    ASSERT_EQ(resolver.requests.size(), duct::ui_theme::kFontRoleCount);
    EXPECT_FLOAT_EQ(resolver.requests.front().sizePx, 56.0F);
    EXPECT_FLOAT_EQ(runtime.fonts[static_cast<std::size_t>(FontRole::Small)].sizePx, 28.0F);
}

TEST(UiTheme, FramebufferScaleDoesNotChangeLogicalFontRequests) {
    RecordingFontResolver resolver;
    const auto source = MakeEditorGraphiteSource();
    const auto result = ResolveThemeTokens(source, resolver, 1.0F, 2.0F);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();

    const auto& runtime = result.Unwrap();
    EXPECT_FLOAT_EQ(runtime.metrics[static_cast<std::size_t>(MetricRole::ControlHeight)], 32.0F);
    EXPECT_FLOAT_EQ(resolver.requests[static_cast<std::size_t>(FontRole::Ui)].sizePx, 19.0F);
    EXPECT_FLOAT_EQ(runtime.fonts[static_cast<std::size_t>(FontRole::Ui)].sizePx, 19.0F);
}

TEST(UiTheme, ResolverFailureIsPropagatedAndInvalidBindingIsRejected) {
    RecordingFontResolver failing;
    failing.fail = true;
    const auto source = MakeEditorGraphiteSource();
    const auto failed = ResolveThemeTokens(source, failing, 1.0F, 1.0F);
    ASSERT_TRUE(failed.IsErr());
    EXPECT_EQ(failed.GetError().Code(), duct::ErrorCode::ResourceNotFound);

    class InvalidResolver final : public IFontResolver {
      public:
        auto ResolveFont(const duct::ui_theme::FontSpec&) -> duct::Result<FontBinding> override {
            return duct::Result<FontBinding>::Ok(FontBinding{});
        }
    } invalid;
    const auto invalidResult = ResolveThemeTokens(source, invalid, 1.0F, 1.0F);
    ASSERT_TRUE(invalidResult.IsErr());
    EXPECT_EQ(invalidResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(UiTheme, RuntimeStoreRequiresAppliedThemeAndExposesTypedLookups) {
    RuntimeStore store;
    EXPECT_EQ(TryColor(store, ColorRole::SurfaceCanvas).GetError().Code(),
              duct::ErrorCode::InvalidData);

    RecordingFontResolver resolver;
    const auto resolved = ResolveThemeTokens(MakeEditorGraphiteSource(), resolver, 1.0F, 1.0F);
    ASSERT_TRUE(resolved.IsOk());
    ASSERT_TRUE(store.Apply(resolved.Unwrap()).IsOk());

    const auto color = TryColor(store, ColorRole::SurfaceCanvas);
    ASSERT_TRUE(color.IsOk());
    EXPECT_FLOAT_EQ(color.Unwrap().x, Srgb8ChannelToLinear(0x14));
    const auto metric = TryMetric(store, MetricRole::BorderWidth);
    ASSERT_TRUE(metric.IsOk());
    EXPECT_FLOAT_EQ(metric.Unwrap(), 1.0F);
    const auto font = TryFont(store, FontRole::Heading);
    ASSERT_TRUE(font.IsOk());
    EXPECT_TRUE(font.Unwrap().handle.IsValid());

    store.Reset();
    EXPECT_EQ(TryFont(store, FontRole::Heading).GetError().Code(), duct::ErrorCode::InvalidData);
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
