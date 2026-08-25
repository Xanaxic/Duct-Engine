#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_style.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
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

class StubFontResolver final : public duct::ui_theme::IUiFontResolver {
  public:
    auto ResolveFont(const duct::ui_theme::UiFontSpec& spec)
        -> duct::Result<duct::ui_theme::UiFontBinding> override {
        if (spec.family.empty() || spec.style.empty() || spec.sizePx <= 0.0F) {
            return duct::Result<duct::ui_theme::UiFontBinding>::Err(
                ErrorCode::InvalidData, "StubFontResolver: invalid font spec",
                duct::ErrorSubsystem::Editor);
        }
        return duct::Result<duct::ui_theme::UiFontBinding>::Ok(duct::ui_theme::UiFontBinding{
            .handle = duct::ui_theme::UiFontHandle{.slot = 1, .generation = 1},
            .sizePx = spec.sizePx,
        });
    }
};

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

[[nodiscard]] auto ApplyThemeStore(duct::ui_theme::UiThemeRuntimeStore& store, float dpiScale)
    -> duct::Result<void> {
    StubFontResolver fonts;
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
    if (source.IsErr()) {
        return duct::Result<void>::Err(std::move(source).TakeError().Code(),
                                       "MakeThemeStore: source failed",
                                       duct::ErrorSubsystem::Editor);
    }
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, dpiScale, dpiScale);
    if (tokens.IsErr()) {
        return duct::Result<void>::Err(std::move(tokens).TakeError().Code(),
                                       "MakeThemeStore: token resolve failed",
                                       duct::ErrorSubsystem::Editor);
    }
    auto applied = store.Apply(tokens.Unwrap());
    if (applied.IsErr()) {
        return duct::Result<void>::Err(std::move(applied).TakeError().Code(),
                                       "MakeThemeStore: store apply failed",
                                       duct::ErrorSubsystem::Editor);
    }
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto MakeIconRegistry() -> duct::ui_runtime::UiIconRegistry {
    duct::ui_runtime::UiIconRegistry icons;
    std::array<duct::ui_runtime::UiIconAtlasDesc,
               duct::ui_runtime::kGeneratedEditorIconAtlasLayouts.size()>
        atlases{};
    for (std::size_t i = 0; i < atlases.size(); ++i) {
        const auto& layout = duct::ui_runtime::kGeneratedEditorIconAtlasLayouts[i];
        atlases[i] = duct::ui_runtime::UiIconAtlasDesc{
            .texture = duct::ui_runtime::UiTextureHandle::Unpack(0x0000000200000001ULL + i),
            .width = layout.width,
            .height = layout.height,
        };
    }
    auto applied = icons.ApplyAtlases(atlases, duct::ui_runtime::GeneratedEditorIconManifest());
    EXPECT_TRUE(applied.IsOk()) << applied.GetError().Message();
    return icons;
}

[[nodiscard]] auto MakeTexturePolicy() -> duct::ui_runtime::UiTexturePolicy {
    duct::ui_runtime::UiTexturePolicy policy;
    const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability[]{
        duct::ui_runtime::UiTextureRoleAvailabilityDesc{
            .role = duct::ui_runtime::UiTextureRole::IconAtlas,
            .availableSlots = 1,
        },
    };
    duct::ui_runtime::UiTexturePolicyDesc desc{};
    desc.availability = availability;
    desc.availabilityCount = 1;
    auto initialized = policy.Initialize(desc);
    EXPECT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    return policy;
}

[[nodiscard]] auto BeginFrameWithScale(duct::dgui::DguiRuntime& runtime,
                                       const duct::ui_theme::UiThemeRuntimeStore& theme,
                                       const duct::ui_runtime::UiIconRegistry& icons,
                                       const duct::ui_runtime::UiTexturePolicy& policy,
                                       duct::ui_runtime::UiScaleEnvironment scale,
                                       std::uint64_t serial)
    -> duct::Result<duct::dgui::DguiFrame> {
    return runtime.BeginFrame(
        duct::ui_runtime::detail::UiFrameContractTestAccess::MakeHost(serial),
        duct::ui_runtime::UiDrawContext{
            .theme = &theme, .icons = &icons, .texturePolicy = &policy, .scale = scale});
}

[[nodiscard]] auto ThemeMetric(const duct::ui_theme::UiThemeRuntimeStore& store,
                               duct::ui_theme::UiMetricRole role) -> float {
    auto metric = duct::ui_theme::TryMetric(store, role);
    EXPECT_TRUE(metric.IsOk()) << metric.GetError().Message();
    return metric.IsOk() ? metric.Unwrap() : 0.0F;
}

} // namespace

TEST(DguiStyle, EmptyThemeStoreReturnsErr) {
    duct::ui_theme::UiThemeRuntimeStore store;
    ASSERT_EQ(store.Current(), nullptr);

    auto result = duct::dgui::ResolveDguiStyle(store);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("empty"), std::string_view::npos);
}

TEST(DguiStyle, ResolvesSemanticRolesWithNonZeroAlpha) {
    duct::ui_theme::UiThemeRuntimeStore store;
    auto applied = ApplyThemeStore(store, 1.0F);
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    ASSERT_NE(store.Current(), nullptr);

    auto style = duct::dgui::ResolveDguiStyle(store);

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    const auto transparent = static_cast<std::size_t>(duct::dgui::DguiSurfaceRole::Transparent);
    for (std::size_t i = 0; i < transparent; ++i) {
        EXPECT_GT(style.Unwrap().surfaces[i].w, 0.0F) << "surface role " << i;
    }
    EXPECT_FLOAT_EQ(style.Unwrap().surfaces[transparent].w, 0.0F);
    EXPECT_GT(
        style.Unwrap().strokes[static_cast<std::size_t>(duct::dgui::DguiStrokeRole::Accent)].w,
        0.0F);
    EXPECT_GT(
        style.Unwrap().strokes[static_cast<std::size_t>(duct::dgui::DguiStrokeRole::Success)].w,
        0.0F);
    EXPECT_GT(
        style.Unwrap().strokes[static_cast<std::size_t>(duct::dgui::DguiStrokeRole::Warning)].w,
        0.0F);
    EXPECT_GT(style.Unwrap().strokes[static_cast<std::size_t>(duct::dgui::DguiStrokeRole::Error)].w,
              0.0F);
}

TEST(DguiStyle, MetricsGridMatchesAuthoredItemSpacing) {
    duct::ui_theme::UiThemeRuntimeStore store;
    auto applied = ApplyThemeStore(store, 1.0F);
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();

    auto style = duct::dgui::ResolveDguiStyle(store);

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_FLOAT_EQ(style.Unwrap().metrics.grid,
                    ThemeMetric(store, duct::ui_theme::UiMetricRole::ItemSpacing));
}

TEST(DguiStyle, MetricsPadMdMatchesAuthoredPanelPadding) {
    duct::ui_theme::UiThemeRuntimeStore store;
    auto applied = ApplyThemeStore(store, 1.0F);
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();

    auto style = duct::dgui::ResolveDguiStyle(store);

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_FLOAT_EQ(style.Unwrap().metrics.padMd,
                    ThemeMetric(store, duct::ui_theme::UiMetricRole::PanelPadding));
}

TEST(DguiStyle, MetricsRadiusSmMatchesAuthoredBorderRadius) {
    duct::ui_theme::UiThemeRuntimeStore store;
    auto applied = ApplyThemeStore(store, 1.0F);
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();

    auto style = duct::dgui::ResolveDguiStyle(store);

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_FLOAT_EQ(style.Unwrap().metrics.radiusSm,
                    ThemeMetric(store, duct::ui_theme::UiMetricRole::BorderRadius));
}

TEST(DguiStyle, MetricsBorderMatchesAuthoredBorderWidth) {
    duct::ui_theme::UiThemeRuntimeStore store;
    auto applied = ApplyThemeStore(store, 1.0F);
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();

    auto style = duct::dgui::ResolveDguiStyle(store);

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_FLOAT_EQ(style.Unwrap().metrics.border,
                    ThemeMetric(store, duct::ui_theme::UiMetricRole::BorderWidth));
}

TEST(DguiStyle, MetricsRowHeightMatchesAuthoredRowHeight) {
    duct::ui_theme::UiThemeRuntimeStore store;
    auto applied = ApplyThemeStore(store, 1.0F);
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();

    auto style = duct::dgui::ResolveDguiStyle(store);

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_FLOAT_EQ(style.Unwrap().metrics.rowHeight,
                    ThemeMetric(store, duct::ui_theme::UiMetricRole::RowHeight));
}

TEST(DguiStyle, MetricsControlHeightMatchesAuthoredControlHeight) {
    duct::ui_theme::UiThemeRuntimeStore store;
    auto applied = ApplyThemeStore(store, 1.0F);
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();

    auto style = duct::dgui::ResolveDguiStyle(store);

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_FLOAT_EQ(style.Unwrap().metrics.controlHeight,
                    ThemeMetric(store, duct::ui_theme::UiMetricRole::ControlHeight));
    EXPECT_FLOAT_EQ(style.Unwrap().metrics.rowHeight,
                    ThemeMetric(store, duct::ui_theme::UiMetricRole::RowHeight));
}

TEST(DguiStyle, MetricsToolbarHeightAddsTwiceAuthoredToolbarPadding) {
    duct::ui_theme::UiThemeRuntimeStore store;
    auto applied = ApplyThemeStore(store, 1.0F);
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();

    auto style = duct::dgui::ResolveDguiStyle(store);

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    const float rowHeight = ThemeMetric(store, duct::ui_theme::UiMetricRole::RowHeight);
    const float toolbarPadding = ThemeMetric(store, duct::ui_theme::UiMetricRole::ToolbarPadding);
    EXPECT_FLOAT_EQ(style.Unwrap().metrics.toolbarHeight, rowHeight + toolbarPadding * 2.0F);
}

TEST(DguiStyle, DerivedPadsGapsAndRadiiFollowAuthoredGridAndRadius) {
    duct::ui_theme::UiThemeRuntimeStore store;
    auto applied = ApplyThemeStore(store, 1.0F);
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();

    auto style = duct::dgui::ResolveDguiStyle(store);

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    const auto& metrics = style.Unwrap().metrics;
    const float grid = ThemeMetric(store, duct::ui_theme::UiMetricRole::ItemSpacing);
    const float padding = ThemeMetric(store, duct::ui_theme::UiMetricRole::PanelPadding);
    const float rounding = ThemeMetric(store, duct::ui_theme::UiMetricRole::BorderRadius);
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
    duct::ui_theme::UiThemeRuntimeStore store;
    auto applied = ApplyThemeStore(store, 1.0F);
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();

    auto style = duct::dgui::ResolveDguiStyle(store);

    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    EXPECT_FLOAT_EQ(style.Unwrap().metrics.gapMd,
                    ThemeMetric(store, duct::ui_theme::UiMetricRole::SectionSpacing));
}

TEST(DguiStyle, MetricsScaleWithThemeDpi) {
    duct::ui_theme::UiThemeRuntimeStore oneX;
    duct::ui_theme::UiThemeRuntimeStore twoX;
    auto appliedOneX = ApplyThemeStore(oneX, 1.0F);
    auto appliedTwoX = ApplyThemeStore(twoX, 2.0F);
    ASSERT_TRUE(appliedOneX.IsOk()) << appliedOneX.GetError().Message();
    ASSERT_TRUE(appliedTwoX.IsOk()) << appliedTwoX.GetError().Message();
    ASSERT_NE(oneX.Current(), nullptr);
    ASSERT_NE(twoX.Current(), nullptr);

    auto styleOneX = duct::dgui::ResolveDguiStyle(oneX);
    auto styleTwoX = duct::dgui::ResolveDguiStyle(twoX);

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
    duct::dgui::DguiRuntime runtime;
    duct::ui_runtime::UiIconRegistry icons = MakeIconRegistry();
    duct::ui_runtime::UiIconRegistry emptyIcons;
    duct::ui_runtime::UiTexturePolicy policy = MakeTexturePolicy();
    duct::ui_theme::UiThemeRuntimeStore store;
    auto applied = ApplyThemeStore(store, 1.0F);
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    ASSERT_NE(store.Current(), nullptr);

    EXPECT_TRUE(duct::dgui::test::BeginFrame(runtime,
                                             duct::ui_runtime::UiDrawContext{
                                                 .theme = nullptr,
                                                 .icons = &icons,
                                                 .texturePolicy = &policy,
                                             })
                    .IsErr());
    EXPECT_TRUE(duct::dgui::test::BeginFrame(runtime,
                                             duct::ui_runtime::UiDrawContext{
                                                 .theme = &store,
                                                 .icons = nullptr,
                                                 .texturePolicy = &policy,
                                             })
                    .IsErr());
    auto emptyIconResult = duct::dgui::test::BeginFrame(runtime, duct::ui_runtime::UiDrawContext{
                                                                     .theme = &store,
                                                                     .icons = &emptyIcons,
                                                                     .texturePolicy = &policy,
                                                                 });
    ASSERT_TRUE(emptyIconResult.IsErr());
    EXPECT_NE(emptyIconResult.GetError().Message().find("icon"), std::string_view::npos);
    EXPECT_TRUE(duct::dgui::test::BeginFrame(runtime,
                                             duct::ui_runtime::UiDrawContext{
                                                 .theme = &store,
                                                 .icons = &icons,
                                                 .texturePolicy = nullptr,
                                             })
                    .IsErr());
}

TEST(DguiContext, RejectsInconsistentScaleBeforeActivatingFrame) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore store;
    auto applied = ApplyThemeStore(store, 1.0F);
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    auto icons = MakeIconRegistry();
    auto policy = MakeTexturePolicy();

    constexpr std::uint64_t serial = 1001;
    auto result = BeginFrameWithScale(runtime, store, icons, policy,
                                      duct::ui_runtime::UiScaleEnvironment{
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
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore store;
    auto applied = ApplyThemeStore(store, 1.0F);
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    auto icons = MakeIconRegistry();
    auto policy = MakeTexturePolicy();

    constexpr std::uint64_t serial = 1002;
    auto result =
        BeginFrameWithScale(runtime, store, icons, policy,
                            duct::ui_runtime::UiScaleEnvironment{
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
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore store;
    auto applied = ApplyThemeStore(store, 1.0F);
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    auto icons = MakeIconRegistry();
    auto policy = MakeTexturePolicy();

    constexpr std::uint64_t serial = 1003;
    auto result = BeginFrameWithScale(runtime, store, icons, policy,
                                      duct::ui_runtime::UiScaleEnvironment{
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
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore store;
    auto applied = ApplyThemeStore(store, 1.0F);
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    ASSERT_NE(store.Current(), nullptr);
    duct::ui_runtime::UiIconRegistry icons = MakeIconRegistry();
    duct::ui_runtime::UiTexturePolicy policy = MakeTexturePolicy();
    const duct::ui_runtime::UiDrawContext ui{
        .theme = &store,
        .icons = &icons,
        .texturePolicy = &policy,
    };

    auto frameResult = duct::dgui::test::BeginFrame(runtime, ui);

    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto resolvedColor = frame.Context().ResolveColor(duct::ui_theme::UiColorRole::TextPrimary);
    ASSERT_TRUE(resolvedColor.IsOk()) << resolvedColor.GetError().Message();
    EXPECT_NE(resolvedColor.Unwrap(), 0U);
    auto resolvedFont = frame.Context().ResolveFont(duct::ui_theme::UiFontRole::Body);
    ASSERT_TRUE(resolvedFont.IsOk()) << resolvedFont.GetError().Message();
    EXPECT_GT(resolvedFont.Unwrap().sizePx, 0.0F);
    auto layoutScale = frame.Context().LayoutScale();
    ASSERT_TRUE(layoutScale.IsOk()) << layoutScale.GetError().Message();
    EXPECT_FLOAT_EQ(layoutScale.Unwrap().Value(), 1.0F);
    EXPECT_GT(frame.Context().Style().metrics.grid, 0.0F);
    auto aborted = frame.Abort();
    EXPECT_TRUE(aborted.IsOk()) << aborted.GetError().Message();
}
