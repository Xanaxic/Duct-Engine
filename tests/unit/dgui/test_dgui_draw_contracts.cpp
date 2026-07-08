#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_style.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <gtest/gtest.h>
#include <imgui.h>

#include <iterator>
#include <string_view>

namespace {

class StubFontResolver final : public duct::imgui_theme::IEditorFontResolver {
  public:
    auto ResolveFont(const duct::imgui_theme::EditorFontSpec& spec)
        -> duct::Result<duct::imgui_theme::EditorFontBinding> override {
        if (spec.family.empty() || spec.style.empty() || spec.sizePx <= 0.0F) {
            return duct::Result<duct::imgui_theme::EditorFontBinding>::Err(
                duct::ErrorCode::InvalidData, "StubFontResolver: invalid font spec");
        }
        return duct::Result<duct::imgui_theme::EditorFontBinding>::Ok(
            duct::imgui_theme::EditorFontBinding{
                .font = static_cast<ImFont*>(static_cast<void*>(&sentinel_))});
    }

  private:
    int sentinel_ = 0;
};

class DefaultImGuiFontResolver final : public duct::imgui_theme::IEditorFontResolver {
  public:
    auto ResolveFont(const duct::imgui_theme::EditorFontSpec& spec)
        -> duct::Result<duct::imgui_theme::EditorFontBinding> override {
        if (spec.family.empty() || spec.style.empty() || spec.sizePx <= 0.0F) {
            return duct::Result<duct::imgui_theme::EditorFontBinding>::Err(
                duct::ErrorCode::InvalidData, "DefaultImGuiFontResolver: invalid font spec");
        }
        ImGuiContext* context = ImGui::GetCurrentContext();
        if (context == nullptr || ImGui::GetIO().Fonts == nullptr ||
            ImGui::GetIO().Fonts->Fonts.empty()) {
            return duct::Result<duct::imgui_theme::EditorFontBinding>::Err(
                duct::ErrorCode::InvalidData, "DefaultImGuiFontResolver: missing default font");
        }
        return duct::Result<duct::imgui_theme::EditorFontBinding>::Ok(
            duct::imgui_theme::EditorFontBinding{
                .font = ImGui::GetIO().Fonts->Fonts[0],
                .sizePx = spec.sizePx,
            });
    }
};

class ImGuiContextGuard {
  public:
    ImGuiContextGuard() {
        IMGUI_CHECKVERSION();
        ctx_ = ImGui::CreateContext();
        ImGui::SetCurrentContext(ctx_);
        ImGui::GetIO().Fonts->AddFontDefault();
        unsigned char* pixels = nullptr;
        int width = 0;
        int height = 0;
        ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        ImGui::GetIO().Fonts->SetTexID(static_cast<ImTextureID>(1));
        ImGui::GetIO().DisplaySize = ImVec2{320.0F, 240.0F};
    }

    ~ImGuiContextGuard() {
        if (ctx_ != nullptr) {
            ImGui::DestroyContext(ctx_);
        }
    }

    ImGuiContextGuard(const ImGuiContextGuard&) = delete;
    auto operator=(const ImGuiContextGuard&) -> ImGuiContextGuard& = delete;

  private:
    ImGuiContext* ctx_ = nullptr;
};

[[nodiscard]] auto ApplyThemeStore(duct::imgui_theme::EditorThemeRuntimeStore& store)
    -> duct::Result<void> {
    DefaultImGuiFontResolver fonts;
    auto source = duct::imgui_theme::MakeThemeSource(
        duct::imgui_theme::EditorThemeId::DuctIndustrialGraphite);
    if (source.IsErr()) {
        return duct::Result<void>::Err(source.GetError(), "ApplyThemeStore: source failed");
    }
    auto tokens = duct::imgui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F);
    if (tokens.IsErr()) {
        return duct::Result<void>::Err(tokens.GetError(), "ApplyThemeStore: token resolve failed");
    }
    return store.Apply(tokens.Unwrap());
}

[[nodiscard]] auto ApplyThemeStoreWithNullFont(duct::imgui_theme::EditorThemeRuntimeStore& store,
                                               duct::imgui_theme::EditorFontRole nullRole)
    -> duct::Result<void> {
    DefaultImGuiFontResolver fonts;
    auto source = duct::imgui_theme::MakeThemeSource(
        duct::imgui_theme::EditorThemeId::DuctIndustrialGraphite);
    if (source.IsErr()) {
        return duct::Result<void>::Err(source.GetError(), "ApplyThemeStore: source failed");
    }
    auto tokens = duct::imgui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F);
    if (tokens.IsErr()) {
        return duct::Result<void>::Err(tokens.GetError(), "ApplyThemeStore: token resolve failed");
    }
    auto runtime = tokens.Unwrap();
    runtime.fonts[static_cast<std::size_t>(nullRole)].font = nullptr;
    return store.Apply(runtime);
}

[[nodiscard]] auto MakeIconRegistry() -> duct::ui_runtime::UiIconRegistry {
    duct::ui_runtime::UiIconRegistry icons;
    constexpr duct::ui_runtime::UiIconAtlasDesc kAtlas{
        .textureId = 0x0000000200000001ULL,
        .width = 512,
        .height = 128,
    };
    auto applied = icons.ApplyAtlas(kAtlas, duct::ui_runtime::GeneratedEditorIconManifest());
    EXPECT_TRUE(applied.IsOk()) << applied.GetMessage();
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
    EXPECT_TRUE(initialized.IsOk()) << initialized.GetMessage();
    return policy;
}

[[nodiscard]] auto MakeEffectCatalog() -> duct::ui_runtime::UiEffectTextureCatalog {
    duct::ui_runtime::UiEffectTextureCatalog catalog;
    const duct::ui_runtime::UiEffectTextureDesc textures[]{
        duct::ui_runtime::UiEffectTextureDesc{
            .role = duct::ui_runtime::UiTextureRole::NoiseAtlas,
            .textureId = 0x0000000300000002ULL,
            .width = 8,
            .height = 8,
        },
        duct::ui_runtime::UiEffectTextureDesc{
            .role = duct::ui_runtime::UiTextureRole::ShadowAtlas,
            .textureId = 0x0000000400000003ULL,
            .width = 32,
            .height = 32,
        },
    };
    auto initialized = catalog.Initialize(textures, std::size(textures));
    EXPECT_TRUE(initialized.IsOk()) << initialized.GetMessage();
    return catalog;
}

struct DrawFixture {
    duct::imgui_theme::EditorThemeRuntimeStore theme{};
    duct::ui_runtime::UiIconRegistry icons{};
    duct::ui_runtime::UiTexturePolicy texturePolicy{};
    duct::ui_runtime::UiEffectTextureCatalog effectTextures{};
    duct::ui_runtime::UiDrawContext ui{};

    DrawFixture()
        : icons(MakeIconRegistry()), texturePolicy(MakeTexturePolicy()),
          effectTextures(MakeEffectCatalog()) {
        auto applied = ApplyThemeStore(theme);
        EXPECT_TRUE(applied.IsOk()) << applied.GetMessage();
        ui = duct::ui_runtime::UiDrawContext{
            .theme = &theme,
            .icons = &icons,
            .texturePolicy = &texturePolicy,
            .effectTextures = &effectTextures,
        };
    }
};

[[nodiscard]] auto TestRect() noexcept -> duct::dgui::DguiRect {
    return duct::dgui::DguiRect{
        .min = duct::dgui::DguiVec2{.x = 16.0F, .y = 20.0F},
        .max = duct::dgui::DguiVec2{.x = 112.0F, .y = 56.0F},
    };
}

void BeginTestWindow() {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{220.0F, 120.0F});
    ImGui::Begin("DGUI draw contracts");
}

void EndTestWindow() {
    ImGui::End();
    ImGui::Render();
}

} // namespace

TEST(DguiDrawContracts, InvalidContextReturnsErr) {
    auto result = duct::dgui::DrawBorder(duct::dgui::DguiContext{}, TestRect(),
                                         duct::dgui::DguiStrokeRole::Subtle, 0.0F, 1.0F);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(DguiDrawContracts, InvalidRoleReturnsErr) {
    ImGuiContextGuard guard;
    DrawFixture fixture;
    BeginTestWindow();
    auto context = duct::dgui::BeginDguiFrame(fixture.ui);
    ASSERT_TRUE(context.IsOk()) << context.GetMessage();

    auto result = duct::dgui::DrawBorder(context.Unwrap(), TestRect(),
                                         static_cast<duct::dgui::DguiStrokeRole>(255), 0.0F, 1.0F);

    EndTestWindow();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("role"), std::string_view::npos);
}

TEST(DguiDrawContracts, MissingIconRegistryReturnsErr) {
    ImGuiContextGuard guard;
    DrawFixture fixture;
    fixture.ui.icons = nullptr;
    auto style = duct::dgui::ResolveDguiStyle(fixture.theme);
    ASSERT_TRUE(style.IsOk()) << style.GetMessage();
    BeginTestWindow();
    const duct::dgui::DguiContext context{
        .ui = &fixture.ui,
        .style = style.Unwrap(),
    };

    auto result = duct::dgui::DrawIcon(context, duct::imgui_theme::EditorIconRole::DuctLogo,
                                       TestRect(), duct::dgui::DguiTextRole::Primary);

    EndTestWindow();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("icon registry"), std::string_view::npos);
}

TEST(DguiDrawContracts, QualityDisabledEffectsAreNoOpOk) {
    ImGuiContextGuard guard;
    DrawFixture fixture;
    BeginTestWindow();
    auto context = duct::dgui::BeginDguiFrame(fixture.ui);
    ASSERT_TRUE(context.IsOk()) << context.GetMessage();
    const duct::dgui::DguiResolvedQuality disabled{
        .activeTier = duct::dgui::DguiVisualTier::Basic,
        .cheapShadow = false,
        .gradient = false,
    };

    auto shadow = duct::dgui::DrawCheapShadow(
        context.Unwrap(), disabled,
        duct::dgui::DguiCheapShadowDesc{.screenRect = TestRect(), .layers = 2});
    auto gradient = duct::dgui::DrawGradientSurface(
        context.Unwrap(), disabled, duct::dgui::DguiGradientSurfaceDesc{.screenRect = TestRect()});
    auto textureShadow = duct::dgui::DrawTextureShadow(
        context.Unwrap(), disabled, duct::dgui::DguiTextureShadowDesc{.screenRect = TestRect()});
    auto noise = duct::dgui::DrawNoiseOverlay(
        context.Unwrap(), disabled, duct::dgui::DguiNoiseOverlayDesc{.screenRect = TestRect()});

    EndTestWindow();
    EXPECT_TRUE(shadow.IsOk()) << shadow.GetMessage();
    EXPECT_TRUE(gradient.IsOk()) << gradient.GetMessage();
    EXPECT_TRUE(textureShadow.IsOk()) << textureShadow.GetMessage();
    EXPECT_TRUE(noise.IsOk()) << noise.GetMessage();
}

TEST(DguiDrawContracts, QualityDisabledDoesNotHideInvalidCheapShadowInput) {
    ImGuiContextGuard guard;
    DrawFixture fixture;
    BeginTestWindow();
    auto context = duct::dgui::BeginDguiFrame(fixture.ui);
    ASSERT_TRUE(context.IsOk()) << context.GetMessage();
    const duct::dgui::DguiResolvedQuality disabled{
        .activeTier = duct::dgui::DguiVisualTier::Basic,
        .cheapShadow = false,
    };

    auto shadow = duct::dgui::DrawCheapShadow(
        context.Unwrap(), disabled,
        duct::dgui::DguiCheapShadowDesc{.screenRect = TestRect(), .layers = 5});

    EndTestWindow();
    ASSERT_TRUE(shadow.IsErr());
    EXPECT_EQ(shadow.GetError(), duct::ErrorCode::InvalidData);
}

TEST(DguiDrawContracts, QualityDisabledDoesNotHideInvalidTextureEffectInput) {
    ImGuiContextGuard guard;
    DrawFixture fixture;
    BeginTestWindow();
    auto context = duct::dgui::BeginDguiFrame(fixture.ui);
    ASSERT_TRUE(context.IsOk()) << context.GetMessage();
    const duct::dgui::DguiResolvedQuality disabled{
        .activeTier = duct::dgui::DguiVisualTier::Basic,
        .textureShadow = false,
        .noiseTexture = false,
    };

    auto shadow = duct::dgui::DrawTextureShadow(
        context.Unwrap(), disabled,
        duct::dgui::DguiTextureShadowDesc{.screenRect = TestRect(), .spread = 0.0F});
    auto noise = duct::dgui::DrawNoiseOverlay(
        context.Unwrap(), disabled,
        duct::dgui::DguiNoiseOverlayDesc{.screenRect = TestRect(), .opacity = 2.0F});

    EndTestWindow();
    ASSERT_TRUE(shadow.IsErr());
    EXPECT_EQ(shadow.GetError(), duct::ErrorCode::InvalidData);
    ASSERT_TRUE(noise.IsErr());
    EXPECT_EQ(noise.GetError(), duct::ErrorCode::InvalidData);
}

TEST(DguiDrawContracts, ProductTextureEffectsRequireEffectCatalog) {
    ImGuiContextGuard guard;
    DrawFixture fixture;
    fixture.ui.effectTextures = nullptr;
    BeginTestWindow();
    auto context = duct::dgui::BeginDguiFrame(fixture.ui);
    ASSERT_TRUE(context.IsOk()) << context.GetMessage();
    const duct::dgui::DguiResolvedQuality product{
        .activeTier = duct::dgui::DguiVisualTier::Product,
        .textureShadow = true,
        .noiseTexture = true,
    };

    auto shadow = duct::dgui::DrawTextureShadow(
        context.Unwrap(), product, duct::dgui::DguiTextureShadowDesc{.screenRect = TestRect()});
    auto noise = duct::dgui::DrawNoiseOverlay(
        context.Unwrap(), product, duct::dgui::DguiNoiseOverlayDesc{.screenRect = TestRect()});

    EndTestWindow();
    ASSERT_TRUE(shadow.IsErr());
    EXPECT_EQ(shadow.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(shadow.GetMessage().find("effect texture catalog"), std::string_view::npos);
    ASSERT_TRUE(noise.IsErr());
    EXPECT_EQ(noise.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(noise.GetMessage().find("effect texture catalog"), std::string_view::npos);
}

TEST(DguiDrawContracts, ProductTextureEffectsReturnErrWhenAtlasMissing) {
    ImGuiContextGuard guard;
    DrawFixture fixture;
    duct::ui_runtime::UiEffectTextureCatalog emptyCatalog;
    ASSERT_TRUE(emptyCatalog.Initialize(nullptr, 0).IsOk());
    fixture.ui.effectTextures = &emptyCatalog;
    BeginTestWindow();
    auto context = duct::dgui::BeginDguiFrame(fixture.ui);
    ASSERT_TRUE(context.IsOk()) << context.GetMessage();
    const duct::dgui::DguiResolvedQuality product{
        .activeTier = duct::dgui::DguiVisualTier::Product,
        .textureShadow = true,
        .noiseTexture = true,
    };

    auto shadow = duct::dgui::DrawTextureShadow(
        context.Unwrap(), product, duct::dgui::DguiTextureShadowDesc{.screenRect = TestRect()});
    auto noise = duct::dgui::DrawNoiseOverlay(
        context.Unwrap(), product, duct::dgui::DguiNoiseOverlayDesc{.screenRect = TestRect()});

    EndTestWindow();
    ASSERT_TRUE(shadow.IsErr());
    EXPECT_NE(shadow.GetMessage().find("shadow atlas"), std::string_view::npos);
    ASSERT_TRUE(noise.IsErr());
    EXPECT_NE(noise.GetMessage().find("noise atlas"), std::string_view::npos);
}

TEST(DguiDrawContracts, ResolvedStyleDrawDoesNotRequireThemeStorePointer) {
    ImGuiContextGuard guard;
    DrawFixture fixture;
    auto style = duct::dgui::ResolveDguiStyle(fixture.theme);
    ASSERT_TRUE(style.IsOk()) << style.GetMessage();
    fixture.ui.theme = nullptr;
    BeginTestWindow();
    const duct::dgui::DguiContext context{
        .ui = &fixture.ui,
        .style = style.Unwrap(),
    };

    auto border =
        duct::dgui::DrawBorder(context, TestRect(), duct::dgui::DguiStrokeRole::Subtle, 0.0F, 1.0F);

    EndTestWindow();
    EXPECT_TRUE(border.IsOk()) << border.GetMessage();
}

TEST(DguiDrawContracts, ValidDrawInsideImGuiFrameReturnsOk) {
    ImGuiContextGuard guard;
    DrawFixture fixture;
    BeginTestWindow();
    auto context = duct::dgui::BeginDguiFrame(fixture.ui);
    ASSERT_TRUE(context.IsOk()) << context.GetMessage();
    const duct::dgui::DguiResolvedQuality quality{
        .activeTier = duct::dgui::DguiVisualTier::Refined,
        .cheapShadow = true,
        .gradient = true,
    };

    EXPECT_TRUE(
        duct::dgui::DrawSurface(context.Unwrap(),
                                duct::dgui::DguiSurfaceDesc{.rect = TestRect(), .radius = 4.0F})
            .IsOk());
    EXPECT_TRUE(duct::dgui::DrawBorder(context.Unwrap(), TestRect(),
                                       duct::dgui::DguiStrokeRole::Accent, 4.0F, 1.0F)
                    .IsOk());
    EXPECT_TRUE(duct::dgui::DrawVerticalAccent(context.Unwrap(), TestRect(),
                                               duct::dgui::DguiStrokeRole::Accent, 3.0F)
                    .IsOk());
    EXPECT_TRUE(duct::dgui::DrawTextClipped(context.Unwrap(), TestRect(),
                                            duct::dgui::DguiTextRole::Primary, "DGUI",
                                            duct::dgui::DguiTextAlign::Center)
                    .IsOk());
    EXPECT_TRUE(duct::dgui::DrawIcon(context.Unwrap(), duct::imgui_theme::EditorIconRole::DuctLogo,
                                     TestRect(), duct::dgui::DguiTextRole::Primary)
                    .IsOk());
    EXPECT_TRUE(duct::dgui::DrawCheapShadow(
                    context.Unwrap(), quality,
                    duct::dgui::DguiCheapShadowDesc{.screenRect = TestRect(), .layers = 2})
                    .IsOk());
    EXPECT_TRUE(duct::dgui::DrawGradientSurface(
                    context.Unwrap(), quality,
                    duct::dgui::DguiGradientSurfaceDesc{.screenRect = TestRect()})
                    .IsOk());

    const duct::dgui::DguiResolvedQuality product{
        .activeTier = duct::dgui::DguiVisualTier::Product,
        .textureShadow = true,
        .noiseTexture = true,
    };
    EXPECT_TRUE(
        duct::dgui::DrawTextureShadow(context.Unwrap(), product,
                                      duct::dgui::DguiTextureShadowDesc{.screenRect = TestRect()})
            .IsOk());
    EXPECT_TRUE(
        duct::dgui::DrawNoiseOverlay(context.Unwrap(), product,
                                     duct::dgui::DguiNoiseOverlayDesc{.screenRect = TestRect()})
            .IsOk());

    EndTestWindow();
}

TEST(DguiDrawContracts, MeasureTextUsesRequestedFontRoleSize) {
    ImGuiContextGuard guard;
    DrawFixture fixture;
    BeginTestWindow();
    auto context = duct::dgui::BeginDguiFrame(fixture.ui);
    ASSERT_TRUE(context.IsOk()) << context.GetMessage();

    auto heading = duct::dgui::MeasureText(context.Unwrap(), "Project",
                                           duct::imgui_theme::EditorFontRole::Heading);
    auto small = duct::dgui::MeasureText(context.Unwrap(), "Project",
                                         duct::imgui_theme::EditorFontRole::Small);

    EndTestWindow();
    ASSERT_TRUE(heading.IsOk()) << heading.GetMessage();
    ASSERT_TRUE(small.IsOk()) << small.GetMessage();
    EXPECT_GT(heading.Unwrap().y, small.Unwrap().y);
}

TEST(DguiDrawContracts, DrawTextClippedAcceptsExplicitFontRole) {
    ImGuiContextGuard guard;
    DrawFixture fixture;
    BeginTestWindow();
    auto context = duct::dgui::BeginDguiFrame(fixture.ui);
    ASSERT_TRUE(context.IsOk()) << context.GetMessage();

    auto result = duct::dgui::DrawTextClipped(
        context.Unwrap(), TestRect(), duct::dgui::DguiTextRole::Primary, "Heading",
        duct::dgui::DguiTextAlign::Center, duct::imgui_theme::EditorFontRole::Heading);

    EndTestWindow();
    EXPECT_TRUE(result.IsOk()) << result.GetMessage();
}

TEST(DguiDrawContracts, DrawTextClippedRejectsNullFontBinding) {
    ImGuiContextGuard guard;
    DrawFixture fixture;
    duct::imgui_theme::EditorThemeRuntimeStore theme;
    auto applied = ApplyThemeStoreWithNullFont(theme, duct::imgui_theme::EditorFontRole::Heading);
    ASSERT_TRUE(applied.IsOk()) << applied.GetMessage();
    fixture.ui.theme = &theme;
    BeginTestWindow();
    auto context = duct::dgui::BeginDguiFrame(fixture.ui);
    ASSERT_TRUE(context.IsOk()) << context.GetMessage();

    auto result = duct::dgui::DrawTextClipped(
        context.Unwrap(), TestRect(), duct::dgui::DguiTextRole::Primary, "Heading",
        duct::dgui::DguiTextAlign::Center, duct::imgui_theme::EditorFontRole::Heading);

    EndTestWindow();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("font"), std::string_view::npos);
}
