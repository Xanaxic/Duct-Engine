#include "tests/shared/ui_draw_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_style.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <gtest/gtest.h>
#include <imgui.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>
#include <utility>

namespace {

using duct::ErrorCode;

class ImGuiContextGuard {
  public:
    ImGuiContextGuard() {
        IMGUI_CHECKVERSION();
        context_ = ImGui::CreateContext();
        ImGui::SetCurrentContext(context_);
        duct::dgui::test::AddLogicalTestFont();
        unsigned char* pixels = nullptr;
        int width = 0;
        int height = 0;
        ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        ImGui::GetIO().Fonts->SetTexID(static_cast<ImTextureID>(1));
        ImGui::GetIO().DisplaySize = ImVec2{320.0F, 240.0F};
    }

    ~ImGuiContextGuard() {
        if (context_ != nullptr) {
            ImGui::DestroyContext(context_);
        }
    }

    ImGuiContextGuard(const ImGuiContextGuard&) = delete;
    auto operator=(const ImGuiContextGuard&) -> ImGuiContextGuard& = delete;

  private:
    ImGuiContext* context_ = nullptr;
};

[[nodiscard]] auto BeginFrameWithScale(duct::dgui::Runtime& runtime,
                                       const duct::ui_theme::RuntimeStore& theme,
                                       const duct::ui_runtime::IconRegistry& icons,
                                       const duct::ui_runtime::TexturePolicy& policy,
                                       duct::ui_runtime::ScaleEnvironment scale,
                                       std::uint64_t serial) -> duct::Result<duct::dgui::Frame> {
    return runtime.BeginFrame(
        duct::ui_runtime::detail::FrameContractTestAccess::MakeHost(serial),
        duct::ui_runtime::UiDrawContext{
            .theme = &theme, .icons = &icons, .texturePolicy = &policy, .scale = scale});
}

[[nodiscard]] auto ThemeMetric(const duct::ui_theme::RuntimeStore& store,
                               duct::ui_theme::MetricRole role) -> float {
    auto metric = duct::ui_theme::TryMetric(store, role);
    EXPECT_TRUE(metric.IsOk()) << metric.GetError().Message();
    return std::move(metric).UnwrapOr(0.0F);
}

} // namespace

TEST(DguiStyle, EmptyThemeStoreReturnsErr) {
    duct::ui_theme::RuntimeStore store;
    ASSERT_EQ(store.Current(), nullptr);

    auto result = duct::dgui::ResolveStyle(store);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("empty"), std::string_view::npos);
}

TEST(DguiStyle, ResolvesSemanticRolesWithNonZeroAlpha) {
    duct::tests::ui_draw::Context store;
    auto applied = store.Initialize({.themeUserScale = 1.0F, .themeFramebufferScale = 1.0F});
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    ASSERT_NE(store.theme.Current(), nullptr);

    auto style = duct::dgui::ResolveStyle(store.theme);

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    const auto transparent = static_cast<std::size_t>(duct::dgui::SurfaceRole::Transparent);
    for (std::size_t i = 0; i < transparent; ++i) {
        EXPECT_GT(style.Unwrap().surfaces[i].w, 0.0F) << "surface role " << i;
    }
    EXPECT_FLOAT_EQ(style.Unwrap().surfaces[transparent].w, 0.0F);
    EXPECT_GT(style.Unwrap().strokes[static_cast<std::size_t>(duct::dgui::StrokeRole::Accent)].w,
              0.0F);
    EXPECT_GT(style.Unwrap().strokes[static_cast<std::size_t>(duct::dgui::StrokeRole::Success)].w,
              0.0F);
    EXPECT_GT(style.Unwrap().strokes[static_cast<std::size_t>(duct::dgui::StrokeRole::Warning)].w,
              0.0F);
    EXPECT_GT(style.Unwrap().strokes[static_cast<std::size_t>(duct::dgui::StrokeRole::Error)].w,
              0.0F);
}

TEST(DguiStyle, MetricsGridMatchesAuthoredItemSpacing) {
    duct::tests::ui_draw::Context store;
    auto applied = store.Initialize({.themeUserScale = 1.0F, .themeFramebufferScale = 1.0F});
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();

    auto style = duct::dgui::ResolveStyle(store.theme);

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_FLOAT_EQ(style.Unwrap().metrics.grid,
                    ThemeMetric(store.theme, duct::ui_theme::MetricRole::ItemSpacing));
}

TEST(DguiStyle, MetricsPadMdMatchesAuthoredPanelPadding) {
    duct::tests::ui_draw::Context store;
    auto applied = store.Initialize({.themeUserScale = 1.0F, .themeFramebufferScale = 1.0F});
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();

    auto style = duct::dgui::ResolveStyle(store.theme);

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_FLOAT_EQ(style.Unwrap().metrics.padMd,
                    ThemeMetric(store.theme, duct::ui_theme::MetricRole::PanelPadding));
}

TEST(DguiStyle, MetricsRadiusSmMatchesAuthoredBorderRadius) {
    duct::tests::ui_draw::Context store;
    auto applied = store.Initialize({.themeUserScale = 1.0F, .themeFramebufferScale = 1.0F});
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();

    auto style = duct::dgui::ResolveStyle(store.theme);

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_FLOAT_EQ(style.Unwrap().metrics.radiusSm,
                    ThemeMetric(store.theme, duct::ui_theme::MetricRole::BorderRadius));
}

TEST(DguiStyle, MetricsBorderMatchesAuthoredBorderWidth) {
    duct::tests::ui_draw::Context store;
    auto applied = store.Initialize({.themeUserScale = 1.0F, .themeFramebufferScale = 1.0F});
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();

    auto style = duct::dgui::ResolveStyle(store.theme);

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_FLOAT_EQ(style.Unwrap().metrics.border,
                    ThemeMetric(store.theme, duct::ui_theme::MetricRole::BorderWidth));
}

TEST(DguiStyle, MetricsRowHeightMatchesAuthoredRowHeight) {
    duct::tests::ui_draw::Context store;
    auto applied = store.Initialize({.themeUserScale = 1.0F, .themeFramebufferScale = 1.0F});
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();

    auto style = duct::dgui::ResolveStyle(store.theme);

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_FLOAT_EQ(style.Unwrap().metrics.rowHeight,
                    ThemeMetric(store.theme, duct::ui_theme::MetricRole::RowHeight));
}

TEST(DguiStyle, MetricsControlHeightMatchesAuthoredControlHeight) {
    duct::tests::ui_draw::Context store;
    auto applied = store.Initialize({.themeUserScale = 1.0F, .themeFramebufferScale = 1.0F});
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();

    auto style = duct::dgui::ResolveStyle(store.theme);

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_FLOAT_EQ(style.Unwrap().metrics.controlHeight,
                    ThemeMetric(store.theme, duct::ui_theme::MetricRole::ControlHeight));
    EXPECT_FLOAT_EQ(style.Unwrap().metrics.rowHeight,
                    ThemeMetric(store.theme, duct::ui_theme::MetricRole::RowHeight));
}

TEST(DguiStyle, MetricsToolbarHeightAddsTwiceAuthoredToolbarPadding) {
    duct::tests::ui_draw::Context store;
    auto applied = store.Initialize({.themeUserScale = 1.0F, .themeFramebufferScale = 1.0F});
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();

    auto style = duct::dgui::ResolveStyle(store.theme);

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    const float rowHeight = ThemeMetric(store.theme, duct::ui_theme::MetricRole::RowHeight);
    const float toolbarPadding =
        ThemeMetric(store.theme, duct::ui_theme::MetricRole::ToolbarPadding);
    EXPECT_FLOAT_EQ(style.Unwrap().metrics.toolbarHeight, rowHeight + toolbarPadding * 2.0F);
}

TEST(DguiStyle, DerivedPadsGapsAndRadiiFollowAuthoredGridAndRadius) {
    duct::tests::ui_draw::Context store;
    auto applied = store.Initialize({.themeUserScale = 1.0F, .themeFramebufferScale = 1.0F});
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();

    auto style = duct::dgui::ResolveStyle(store.theme);

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    const auto& metrics = style.Unwrap().metrics;
    const float grid = ThemeMetric(store.theme, duct::ui_theme::MetricRole::ItemSpacing);
    const float padding = ThemeMetric(store.theme, duct::ui_theme::MetricRole::PanelPadding);
    const float rounding = ThemeMetric(store.theme, duct::ui_theme::MetricRole::BorderRadius);
    EXPECT_FLOAT_EQ(metrics.padXs, grid * 0.5F);
    EXPECT_FLOAT_EQ(metrics.padSm, grid);
    EXPECT_FLOAT_EQ(metrics.padLg, padding + grid);
    EXPECT_FLOAT_EQ(metrics.padXl, padding + grid * 2.0F);
    EXPECT_FLOAT_EQ(metrics.gapXs, grid * 0.5F);
    EXPECT_FLOAT_EQ(metrics.gapSm, grid);
    EXPECT_FLOAT_EQ(metrics.radiusXs, rounding * 0.5F);
    EXPECT_FLOAT_EQ(metrics.radiusMd, rounding * 2.0F);
    EXPECT_FLOAT_EQ(metrics.radiusLg, rounding * 3.0F);
}

TEST(DguiStyle, MetricsGapMdMatchesAuthoredSectionSpacing) {
    duct::tests::ui_draw::Context store;
    auto applied = store.Initialize({.themeUserScale = 1.0F, .themeFramebufferScale = 1.0F});
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();

    auto style = duct::dgui::ResolveStyle(store.theme);

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_FLOAT_EQ(style.Unwrap().metrics.gapMd,
                    ThemeMetric(store.theme, duct::ui_theme::MetricRole::SectionSpacing));
}

TEST(DguiStyle, MetricsScaleWithThemeDpi) {
    duct::tests::ui_draw::Context oneX;
    duct::tests::ui_draw::Context twoX;
    auto appliedOneX = oneX.Initialize({.themeUserScale = 1.0F, .themeFramebufferScale = 1.0F});
    auto appliedTwoX = twoX.Initialize({.themeUserScale = 2.0F, .themeFramebufferScale = 2.0F});
    ASSERT_TRUE(appliedOneX.IsOk()) << appliedOneX.GetError().Message();
    ASSERT_TRUE(appliedTwoX.IsOk()) << appliedTwoX.GetError().Message();
    ASSERT_NE(oneX.theme.Current(), nullptr);
    ASSERT_NE(twoX.theme.Current(), nullptr);

    auto styleOneX = duct::dgui::ResolveStyle(oneX.theme);
    auto styleTwoX = duct::dgui::ResolveStyle(twoX.theme);

    ASSERT_TRUE(styleOneX.IsOk()) << styleOneX.GetError().Message();
    ASSERT_TRUE(styleTwoX.IsOk()) << styleTwoX.GetError().Message();
    EXPECT_FLOAT_EQ(styleTwoX.Unwrap().metrics.grid, styleOneX.Unwrap().metrics.grid * 2.0F);
    EXPECT_FLOAT_EQ(styleTwoX.Unwrap().metrics.rowHeight,
                    styleOneX.Unwrap().metrics.rowHeight * 2.0F);
    EXPECT_FLOAT_EQ(styleTwoX.Unwrap().metrics.radiusSm,
                    styleOneX.Unwrap().metrics.radiusSm * 2.0F);
}

TEST(DguiContext, NullDrawContextMembersReturnErr) {
    ImGuiContextGuard guard;
    duct::dgui::Runtime runtime;
    duct::ui_runtime::IconRegistry emptyIcons;
    duct::tests::ui_draw::Context store;
    auto applied = store.Initialize({.themeUserScale = 1.0F, .themeFramebufferScale = 1.0F});
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    ASSERT_NE(store.theme.Current(), nullptr);

    EXPECT_TRUE(duct::dgui::test::BeginFrame(runtime,
                                             duct::ui_runtime::UiDrawContext{
                                                 .theme = nullptr,
                                                 .icons = &store.icons,
                                                 .texturePolicy = &store.texturePolicy,
                                             })
                    .IsErr());
    EXPECT_TRUE(duct::dgui::test::BeginFrame(runtime,
                                             duct::ui_runtime::UiDrawContext{
                                                 .theme = &store.theme,
                                                 .icons = nullptr,
                                                 .texturePolicy = &store.texturePolicy,
                                             })
                    .IsErr());
    auto emptyIconResult =
        duct::dgui::test::BeginFrame(runtime, duct::ui_runtime::UiDrawContext{
                                                  .theme = &store.theme,
                                                  .icons = &emptyIcons,
                                                  .texturePolicy = &store.texturePolicy,
                                              });
    ASSERT_TRUE(emptyIconResult.IsErr());
    EXPECT_NE(emptyIconResult.GetError().Message().find("icon"), std::string_view::npos);
    EXPECT_TRUE(duct::dgui::test::BeginFrame(runtime,
                                             duct::ui_runtime::UiDrawContext{
                                                 .theme = &store.theme,
                                                 .icons = &store.icons,
                                                 .texturePolicy = nullptr,
                                             })
                    .IsErr());
}

TEST(DguiContext, RejectsInconsistentScaleBeforeActivatingFrame) {
    ImGuiContextGuard guard;
    duct::dgui::Runtime runtime;
    duct::tests::ui_draw::Context store;
    auto applied = store.Initialize({.themeUserScale = 1.0F, .themeFramebufferScale = 1.0F});
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();

    constexpr std::uint64_t serial = 1001;
    auto result = BeginFrameWithScale(runtime, store.theme, store.icons, store.texturePolicy,
                                      duct::ui_runtime::ScaleEnvironment{
                                          .framebufferScale = 1.0F,
                                          .userScale = 1.5F,
                                          .fontRasterScale = 1.0F,
                                      },
                                      serial);

    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(result.GetError().Message().find("DGUI context/frame"), std::string_view::npos);
    EXPECT_FALSE(runtime.IsFrameActive(serial));
}

TEST(DguiContext, RejectsNonFiniteScaleBeforeActivatingFrame) {
    ImGuiContextGuard guard;
    duct::dgui::Runtime runtime;
    duct::tests::ui_draw::Context store;
    auto applied = store.Initialize({.themeUserScale = 1.0F, .themeFramebufferScale = 1.0F});
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();

    constexpr std::uint64_t serial = 1002;
    auto result =
        BeginFrameWithScale(runtime, store.theme, store.icons, store.texturePolicy,
                            duct::ui_runtime::ScaleEnvironment{
                                .framebufferScale = std::numeric_limits<float>::quiet_NaN(),
                                .userScale = 1.0F,
                                .fontRasterScale = 1.0F,
                            },
                            serial);

    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(result.GetError().Message().find("DGUI context/frame"), std::string_view::npos);
    EXPECT_FALSE(runtime.IsFrameActive(serial));
}

TEST(DguiContext, RejectsOutOfRangeScaleBeforeActivatingFrame) {
    ImGuiContextGuard guard;
    duct::dgui::Runtime runtime;
    duct::tests::ui_draw::Context store;
    auto applied = store.Initialize({.themeUserScale = 1.0F, .themeFramebufferScale = 1.0F});
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();

    constexpr std::uint64_t serial = 1003;
    auto result = BeginFrameWithScale(runtime, store.theme, store.icons, store.texturePolicy,
                                      duct::ui_runtime::ScaleEnvironment{
                                          .framebufferScale = 9.0F,
                                          .userScale = 1.0F,
                                          .fontRasterScale = 9.0F,
                                      },
                                      serial);

    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(result.GetError().Message().find("DGUI context/frame"), std::string_view::npos);
    EXPECT_FALSE(runtime.IsFrameActive(serial));
}

TEST(DguiContext, ValidDrawContextReturnsResolvedStyle) {
    ImGuiContextGuard guard;
    duct::dgui::Runtime runtime;
    duct::tests::ui_draw::Context store;
    auto applied = store.Initialize({.themeUserScale = 1.0F, .themeFramebufferScale = 1.0F});
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    ASSERT_NE(store.theme.Current(), nullptr);

    auto frameResult = duct::dgui::test::BeginFrame(runtime, store.ui);

    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto resolvedColor = frame.Context().ResolveColor(duct::ui_theme::ColorRole::TextPrimary);
    ASSERT_TRUE(resolvedColor.IsOk()) << resolvedColor.GetError().Message();
    EXPECT_NE(resolvedColor.Unwrap(), 0U);
    auto resolvedFont = frame.Context().ResolveFont(duct::ui_theme::FontRole::Body);
    ASSERT_TRUE(resolvedFont.IsOk()) << resolvedFont.GetError().Message();
    EXPECT_GT(resolvedFont.Unwrap().sizePx, 0.0F);
    auto layoutScale = frame.Context().LayoutScale();
    ASSERT_TRUE(layoutScale.IsOk()) << layoutScale.GetError().Message();
    EXPECT_FLOAT_EQ(layoutScale.Unwrap().Value(), 1.0F);
    EXPECT_GT(frame.Context().Style().metrics.grid, 0.0F);
    auto aborted = frame.Abort();
    EXPECT_TRUE(aborted.IsOk()) << aborted.GetError().Message();
}
