#include "engine/ui/imgui_theme/imgui_theme.h"
#include "engine/ui/imgui_theme/imgui_theme_tokens.h"

#include "engine/core/error/error_code.h"
#include "engine/core/math/vec4.h"

#include <imgui.h>

#include <gtest/gtest.h>

#include <cstdint>

namespace {

using duct::ErrorCode;
using duct::imgui_theme::EditorColorRole;
using duct::imgui_theme::EditorFontBinding;
using duct::imgui_theme::EditorFontRole;
using duct::imgui_theme::EditorFontSpec;
using duct::imgui_theme::EditorIconRole;
using duct::imgui_theme::EditorSpacingRole;
using duct::imgui_theme::EditorThemeId;
using duct::imgui_theme::EditorThemeRuntimeStore;
using duct::imgui_theme::EditorThemeRuntimeTokens;
using duct::imgui_theme::EditorThemeSourceTokens;
using duct::imgui_theme::IEditorFontResolver;
using duct::imgui_theme::LinearChannelToSrgb8;
using duct::imgui_theme::LinearColorToSrgb8;
using duct::imgui_theme::MakeDuctIndustrialGraphiteSource;
using duct::imgui_theme::MakeLinearColorFromSrgb8;
using duct::imgui_theme::MakeThemeSource;
using duct::imgui_theme::ResolveThemeTokens;
using duct::imgui_theme::Srgb8ChannelToLinear;
using duct::imgui_theme::TryColor;
using duct::imgui_theme::TrySpacing;

/// Font resolver that succeeds for every non-empty family and returns a
/// sentinel ImFont* (the address of a local counter, unique per call). Used
/// to verify the success path without a real font atlas.
class StubFontResolver final : public IEditorFontResolver {
  public:
    auto ResolveFont(const EditorFontSpec& spec) -> duct::Result<EditorFontBinding> override {
        if (spec.family.empty()) {
            return duct::Result<EditorFontBinding>::Err(ErrorCode::InvalidData,
                                                        "StubFontResolver: empty family");
        }
        if (spec.style.empty()) {
            return duct::Result<EditorFontBinding>::Err(ErrorCode::InvalidData,
                                                        "StubFontResolver: empty style");
        }
        if (spec.sizePx <= 0.0F) {
            return duct::Result<EditorFontBinding>::Err(ErrorCode::InvalidData,
                                                        "StubFontResolver: non-positive size");
        }
        // Return a non-null sentinel derived from a stable local address plus
        // a counter to make each call unique. We never dereference it.
        ++counter_;
        auto* sentinel = static_cast<ImFont*>(static_cast<void*>(&sentinelStorage_));
        EditorFontBinding binding{.font = sentinel};
        return duct::Result<EditorFontBinding>::Ok(binding);
    }

  private:
    // A stable address used as a non-null ImFont* sentinel. We never
    // dereference it; it only has to be unique and non-null.
    int sentinelStorage_ = 0;
    std::uintptr_t counter_ = 0;
};

/// Font resolver that always fails. Used to verify ResolveThemeTokens
/// propagates Err rather than silently falling back to a default font.
class AlwaysFailFontResolver final : public IEditorFontResolver {
  public:
    auto ResolveFont(const EditorFontSpec& /*spec*/) -> duct::Result<EditorFontBinding> override {
        return duct::Result<EditorFontBinding>::Err(ErrorCode::InvalidData,
                                                    "AlwaysFailFontResolver: forced failure");
    }
};

/// RAII ImGui context guard for tests that need a live context.
class ImGuiContextGuard {
  public:
    ImGuiContextGuard() {
        IMGUI_CHECKVERSION();
        ctx_ = ImGui::CreateContext();
        ImGui::SetCurrentContext(ctx_);
        ImGui::GetIO().Fonts->AddFontDefault();
    }
    ~ImGuiContextGuard() {
        if (ctx_ != nullptr) {
            ImGui::DestroyContext(ctx_);
        }
    }
    ImGuiContextGuard(const ImGuiContextGuard&) = delete;
    auto operator=(const ImGuiContextGuard&) -> ImGuiContextGuard& = delete;
    ImGuiContextGuard(ImGuiContextGuard&&) = delete;
    auto operator=(ImGuiContextGuard&&) -> ImGuiContextGuard& = delete;

  private:
    ImGuiContext* ctx_ = nullptr;
};

[[nodiscard]] auto ColorsEqual(const EditorThemeSourceTokens& t, EditorColorRole lhs,
                               EditorColorRole rhs) -> bool {
    const auto& a = t.colors[static_cast<std::size_t>(lhs)];
    const auto& b = t.colors[static_cast<std::size_t>(rhs)];
    return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
}

} // namespace

// ---- Source token defaults ----

TEST(EditorThemeSourceTokens, DefaultConstructsToZero) {
    EditorThemeSourceTokens t{};
    for (std::size_t i = 0; i < t.colors.size(); ++i) {
        EXPECT_EQ(t.colors[i].x, 0.0F);
        EXPECT_EQ(t.colors[i].y, 0.0F);
        EXPECT_EQ(t.colors[i].z, 0.0F);
        EXPECT_EQ(t.colors[i].w, 0.0F);
    }
    for (std::size_t i = 0; i < t.spacing.size(); ++i) {
        EXPECT_EQ(t.spacing[i], 0.0F);
    }
    for (std::size_t i = 0; i < t.fonts.size(); ++i) {
        EXPECT_TRUE(t.fonts[i].family.empty());
        EXPECT_TRUE(t.fonts[i].style.empty());
        EXPECT_EQ(t.fonts[i].sizePx, 0.0F);
    }
}

// ---- Sentinel counts ----

TEST(EditorThemeRoleCounts, SentinelCountsMatchEnumSize) {
    EXPECT_EQ(duct::imgui_theme::kEditorColorRoleCount,
              static_cast<std::size_t>(EditorColorRole::InfoActive) + 1);
    EXPECT_EQ(duct::imgui_theme::kEditorSpacingRoleCount,
              static_cast<std::size_t>(EditorSpacingRole::DockTabPadding) + 1);
    EXPECT_EQ(duct::imgui_theme::kEditorFontRoleCount,
              static_cast<std::size_t>(EditorFontRole::Mono) + 1);
    EXPECT_EQ(duct::imgui_theme::kEditorIconRoleCount,
              static_cast<std::size_t>(EditorIconRole::ChromeClose) + 1);
}

// ---- Color space ----

TEST(ThemeColorSpace, Srgb8RoundTripPreservesAuthoringHex) {
    constexpr std::uint8_t kSamples[] = {0x00, 0x0A, 0x20, 0x80, 0xF5, 0xFF};
    for (const std::uint8_t sample : kSamples) {
        const float linear = Srgb8ChannelToLinear(sample);
        EXPECT_EQ(LinearChannelToSrgb8(linear), sample) << "channel 0x" << std::hex
                                                        << static_cast<int>(sample);
    }

    const auto linear = MakeLinearColorFromSrgb8(0xF5, 0x80, 0x20, 1.0F);
    const auto srgb = LinearColorToSrgb8(linear);
    EXPECT_EQ(srgb.r, 0xF5);
    EXPECT_EQ(srgb.g, 0x80);
    EXPECT_EQ(srgb.b, 0x20);
    EXPECT_FLOAT_EQ(srgb.a, 1.0F);

    // Mid-gray sRGB is darker in linear storage; do not treat runtime floats as sRGB.
    const float midLinear = Srgb8ChannelToLinear(0x80);
    EXPECT_LT(midLinear, 0.5F);
    EXPECT_NEAR(midLinear, 0.2158605F, 1.0e-5F);
}

TEST(MakeDuctIndustrialGraphiteSource, AccentStoresLinearNotSrgbFloat) {
    const auto t = MakeDuctIndustrialGraphiteSource();
    const auto& accent = t.colors[static_cast<std::size_t>(EditorColorRole::Accent)];
    const auto expected = MakeLinearColorFromSrgb8(0xF5, 0x80, 0x20, 1.0F);
    EXPECT_NEAR(accent.x, expected.x, 1.0e-6F);
    EXPECT_NEAR(accent.y, expected.y, 1.0e-6F);
    EXPECT_NEAR(accent.z, expected.z, 1.0e-6F);
    EXPECT_FLOAT_EQ(accent.w, 1.0F);

    const auto srgb = LinearColorToSrgb8(accent);
    EXPECT_EQ(srgb.r, 0xF5);
    EXPECT_EQ(srgb.g, 0x80);
    EXPECT_EQ(srgb.b, 0x20);
}

// ---- Factory ----

TEST(MakeDuctIndustrialGraphiteSource, EveryColorRoleIsNonZero) {
    const auto t = MakeDuctIndustrialGraphiteSource();
    for (std::size_t i = 0; i < t.colors.size(); ++i) {
        const auto& c = t.colors[i];
        // A filled color has non-zero alpha at minimum. We do not require
        // non-zero RGB (a pure black surface is legitimately (0,0,0,1)), so
        // alpha is the "filled" signal.
        EXPECT_GT(c.w, 0.0F) << "color role " << i << " has zero alpha (unfilled)";
    }
}

TEST(MakeDuctIndustrialGraphiteSource, SemanticStateColorsAreDistinct) {
    const auto t = MakeDuctIndustrialGraphiteSource();

    EXPECT_FALSE(ColorsEqual(t, EditorColorRole::Error, EditorColorRole::ErrorHovered));
    EXPECT_FALSE(ColorsEqual(t, EditorColorRole::ErrorHovered, EditorColorRole::ErrorActive));
    EXPECT_FALSE(ColorsEqual(t, EditorColorRole::Error, EditorColorRole::ErrorActive));

    EXPECT_FALSE(ColorsEqual(t, EditorColorRole::Warning, EditorColorRole::WarningHovered));
    EXPECT_FALSE(ColorsEqual(t, EditorColorRole::WarningHovered, EditorColorRole::WarningActive));
    EXPECT_FALSE(ColorsEqual(t, EditorColorRole::Warning, EditorColorRole::WarningActive));

    EXPECT_FALSE(ColorsEqual(t, EditorColorRole::Success, EditorColorRole::SuccessHovered));
    EXPECT_FALSE(ColorsEqual(t, EditorColorRole::SuccessHovered, EditorColorRole::SuccessActive));
    EXPECT_FALSE(ColorsEqual(t, EditorColorRole::Success, EditorColorRole::SuccessActive));
}

TEST(MakeDuctIndustrialGraphiteSource, EverySpacingRoleIsPositive) {
    const auto t = MakeDuctIndustrialGraphiteSource();
    for (std::size_t i = 0; i < t.spacing.size(); ++i) {
        EXPECT_GT(t.spacing[i], 0.0F) << "spacing role " << i << " is non-positive";
    }
}

TEST(MakeDuctIndustrialGraphiteSource, FontSpecsUseAssetBackedFamilies) {
    const auto t = MakeDuctIndustrialGraphiteSource();
    const auto& title = t.fonts[static_cast<std::size_t>(EditorFontRole::Title)];
    EXPECT_EQ(title.family, "Inter");
    EXPECT_EQ(title.style, "SemiBold");
    EXPECT_FLOAT_EQ(title.sizePx, 18.0F);

    const auto& heading = t.fonts[static_cast<std::size_t>(EditorFontRole::Heading)];
    EXPECT_EQ(heading.family, "Inter");
    EXPECT_EQ(heading.style, "Medium");
    EXPECT_FLOAT_EQ(heading.sizePx, 15.0F);

    const auto& ui = t.fonts[static_cast<std::size_t>(EditorFontRole::Ui)];
    EXPECT_EQ(ui.family, "Inter");
    EXPECT_EQ(ui.style, "Regular");
    EXPECT_FLOAT_EQ(ui.sizePx, 14.0F);

    const auto& small = t.fonts[static_cast<std::size_t>(EditorFontRole::Small)];
    EXPECT_EQ(small.family, "Inter");
    EXPECT_EQ(small.style, "Regular");
    EXPECT_FLOAT_EQ(small.sizePx, 12.0F);

    const auto& mono = t.fonts[static_cast<std::size_t>(EditorFontRole::Mono)];
    EXPECT_EQ(mono.family, "JetBrains Mono");
    EXPECT_EQ(mono.style, "Regular");
    EXPECT_FLOAT_EQ(mono.sizePx, 13.0F);
}

TEST(MakeThemeSource, DuctIndustrialGraphiteEqualsFactory) {
    auto viaId = MakeThemeSource(EditorThemeId::DuctIndustrialGraphite);
    ASSERT_TRUE(viaId.IsOk()) << viaId.GetMessage();
    const auto direct = MakeDuctIndustrialGraphiteSource();
    const auto& a = viaId.Unwrap();
    EXPECT_EQ(a.colors.size(), direct.colors.size());
    for (std::size_t i = 0; i < a.colors.size(); ++i) {
        EXPECT_EQ(a.colors[i].x, direct.colors[i].x);
        EXPECT_EQ(a.colors[i].y, direct.colors[i].y);
        EXPECT_EQ(a.colors[i].z, direct.colors[i].z);
        EXPECT_EQ(a.colors[i].w, direct.colors[i].w);
    }
    EXPECT_EQ(a.rounding, direct.rounding);
    EXPECT_EQ(a.borderSize, direct.borderSize);
    EXPECT_EQ(a.disabledAlpha, direct.disabledAlpha);
}

TEST(MakeThemeSource, UnknownIdReturnsErr) {
    // Cast an out-of-range value to exercise the default branch.
    const auto badId = static_cast<EditorThemeId>(0xFF);
    auto result = MakeThemeSource(badId);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), ErrorCode::InvalidData);
}

// ---- ResolveThemeTokens ----

TEST(ResolveThemeTokens, ScalesSpacingByDpi) {
    const auto src = MakeDuctIndustrialGraphiteSource();
    StubFontResolver fonts;
    auto rt = ResolveThemeTokens(src, fonts, 2.0F);
    ASSERT_TRUE(rt.IsOk()) << rt.GetMessage();
    const auto& tokens = rt.Unwrap();
    for (std::size_t i = 0; i < src.spacing.size(); ++i) {
        EXPECT_FLOAT_EQ(tokens.spacing[i], src.spacing[i] * 2.0F)
            << "spacing role " << i << " not scaled by dpi";
    }
    EXPECT_FLOAT_EQ(tokens.rounding, src.rounding * 2.0F);
}

TEST(ResolveThemeTokens, CopiesColorsUnchanged) {
    const auto src = MakeDuctIndustrialGraphiteSource();
    StubFontResolver fonts;
    auto rt = ResolveThemeTokens(src, fonts, 1.0F);
    ASSERT_TRUE(rt.IsOk()) << rt.GetMessage();
    const auto& tokens = rt.Unwrap();
    for (std::size_t i = 0; i < src.colors.size(); ++i) {
        EXPECT_EQ(tokens.colors[i].x, src.colors[i].x);
        EXPECT_EQ(tokens.colors[i].y, src.colors[i].y);
        EXPECT_EQ(tokens.colors[i].z, src.colors[i].z);
        EXPECT_EQ(tokens.colors[i].w, src.colors[i].w);
    }
}

TEST(ResolveThemeTokens, FontsResolvedByResolver) {
    const auto src = MakeDuctIndustrialGraphiteSource();
    StubFontResolver fonts;
    auto rt = ResolveThemeTokens(src, fonts, 1.0F);
    ASSERT_TRUE(rt.IsOk()) << rt.GetMessage();
    const auto& tokens = rt.Unwrap();
    for (std::size_t i = 0; i < tokens.fonts.size(); ++i) {
        EXPECT_NE(tokens.fonts[i].font, nullptr) << "font role " << i << " not resolved";
    }
}

TEST(ResolveThemeTokens, ResolverFailureReturnsErr) {
    const auto src = MakeDuctIndustrialGraphiteSource();
    AlwaysFailFontResolver fonts;
    auto rt = ResolveThemeTokens(src, fonts, 1.0F);
    ASSERT_TRUE(rt.IsErr());
    EXPECT_EQ(rt.GetError(), ErrorCode::InvalidData);
}

TEST(ResolveThemeTokens, InvalidDpiScaleReturnsErr) {
    const auto src = MakeDuctIndustrialGraphiteSource();
    StubFontResolver fonts;
    EXPECT_TRUE(ResolveThemeTokens(src, fonts, 0.0F).IsErr());
    EXPECT_TRUE(ResolveThemeTokens(src, fonts, -1.0F).IsErr());
    EXPECT_TRUE(ResolveThemeTokens(src, fonts, 9.0F).IsErr());
}

// ---- Pure accessors ----

TEST(ThemeAccessors, TryColorReturnsRuntimeTokenValue) {
    const auto src = MakeDuctIndustrialGraphiteSource();
    StubFontResolver fonts;
    auto rt = ResolveThemeTokens(src, fonts, 1.0F);
    ASSERT_TRUE(rt.IsOk());
    EditorThemeRuntimeStore store;
    ASSERT_TRUE(store.Apply(rt.Unwrap()).IsOk());

    const auto windowBg = TryColor(store, EditorColorRole::WindowBg);
    ASSERT_TRUE(windowBg.IsOk()) << windowBg.GetMessage();
    EXPECT_EQ(windowBg.Unwrap().x,
              src.colors[static_cast<std::size_t>(EditorColorRole::WindowBg)].x);
    EXPECT_EQ(windowBg.Unwrap().y,
              src.colors[static_cast<std::size_t>(EditorColorRole::WindowBg)].y);
}

TEST(ThemeAccessors, TrySpacingReturnsScaledValue) {
    const auto src = MakeDuctIndustrialGraphiteSource();
    StubFontResolver fonts;
    auto rt = ResolveThemeTokens(src, fonts, 2.0F);
    ASSERT_TRUE(rt.IsOk());
    EditorThemeRuntimeStore store;
    ASSERT_TRUE(store.Apply(rt.Unwrap()).IsOk());

    const auto spacing = TrySpacing(store, EditorSpacingRole::ItemSpacing);
    ASSERT_TRUE(spacing.IsOk()) << spacing.GetMessage();
    EXPECT_FLOAT_EQ(spacing.Unwrap(),
                    src.spacing[static_cast<std::size_t>(EditorSpacingRole::ItemSpacing)] * 2.0F);
}

// ---- Store ----

TEST(EditorThemeRuntimeStore, EmptyStoreReturnsNullCurrent) {
    EditorThemeRuntimeStore store;
    EXPECT_EQ(store.Current(), nullptr);
}

TEST(EditorThemeRuntimeStore, ApplyStoresTokens) {
    const auto src = MakeDuctIndustrialGraphiteSource();
    StubFontResolver fonts;
    auto rt = ResolveThemeTokens(src, fonts, 1.0F);
    ASSERT_TRUE(rt.IsOk());
    EditorThemeRuntimeStore store;
    ASSERT_TRUE(store.Apply(rt.Unwrap()).IsOk());
    ASSERT_NE(store.Current(), nullptr);
    EXPECT_EQ(store.Current()->colors[static_cast<std::size_t>(EditorColorRole::WindowBg)].x,
              src.colors[static_cast<std::size_t>(EditorColorRole::WindowBg)].x);
}

TEST(EditorThemeRuntimeStore, ServiceAccessorReadsFromStore) {
    const auto src = MakeDuctIndustrialGraphiteSource();
    StubFontResolver fonts;
    auto rt = ResolveThemeTokens(src, fonts, 1.0F);
    ASSERT_TRUE(rt.IsOk());
    EditorThemeRuntimeStore store;
    ASSERT_TRUE(store.Apply(rt.Unwrap()).IsOk());

    const auto direct = store.Current()->colors[static_cast<std::size_t>(EditorColorRole::Accent)];
    const auto viaStore = TryColor(store, EditorColorRole::Accent);
    ASSERT_TRUE(viaStore.IsOk()) << viaStore.GetMessage();
    EXPECT_EQ(direct.x, viaStore.Unwrap().x);
    EXPECT_EQ(direct.y, viaStore.Unwrap().y);
    EXPECT_EQ(direct.z, viaStore.Unwrap().z);
    EXPECT_EQ(direct.w, viaStore.Unwrap().w);
}

TEST(EditorThemeRuntimeStore, ServiceAccessorOnEmptyStoreReturnsErr) {
    EditorThemeRuntimeStore store;
    const auto color = TryColor(store, EditorColorRole::WindowBg);
    ASSERT_TRUE(color.IsErr());
    EXPECT_EQ(color.GetError(), ErrorCode::InvalidData);

    const auto spacing = TrySpacing(store, EditorSpacingRole::ItemSpacing);
    ASSERT_TRUE(spacing.IsErr());
    EXPECT_EQ(spacing.GetError(), ErrorCode::InvalidData);
}

TEST(EditorThemeRuntimeStore, ServiceAccessorRejectsInvalidRoles) {
    const auto src = MakeDuctIndustrialGraphiteSource();
    StubFontResolver fonts;
    auto rt = ResolveThemeTokens(src, fonts, 1.0F);
    ASSERT_TRUE(rt.IsOk());
    EditorThemeRuntimeStore store;
    ASSERT_TRUE(store.Apply(rt.Unwrap()).IsOk());

    const auto color = TryColor(store, static_cast<EditorColorRole>(-1));
    ASSERT_TRUE(color.IsErr());
    EXPECT_EQ(color.GetError(), ErrorCode::InvalidData);

    const auto spacing = TrySpacing(store, static_cast<EditorSpacingRole>(-1));
    ASSERT_TRUE(spacing.IsErr());
    EXPECT_EQ(spacing.GetError(), ErrorCode::InvalidData);
}

// ---- ApplyThemeToImGuiStyle ----

TEST(ApplyThemeToImGuiStyle, WithoutContextReturnsErr) {
    // Ensure no context is current on this thread.
    ImGui::SetCurrentContext(nullptr);
    EditorThemeRuntimeTokens tokens{};
    auto result = duct::imgui_theme::ApplyThemeToImGuiStyle(tokens);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), ErrorCode::InvalidData);
}

TEST(ApplyThemeToImGuiStyle, WithContextWritesStyle) {
    ImGuiContextGuard guard;
    const auto src = MakeDuctIndustrialGraphiteSource();
    StubFontResolver fonts;
    auto rt = ResolveThemeTokens(src, fonts, 1.0F);
    ASSERT_TRUE(rt.IsOk());

    auto result = duct::imgui_theme::ApplyThemeToImGuiStyle(rt.Unwrap());
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();

    const ImGuiStyle& style = ImGui::GetStyle();
    const auto windowBg = rt.Unwrap().colors[static_cast<std::size_t>(EditorColorRole::WindowBg)];
    EXPECT_FLOAT_EQ(style.Colors[ImGuiCol_WindowBg].x, windowBg.x);
    EXPECT_FLOAT_EQ(style.Colors[ImGuiCol_WindowBg].y, windowBg.y);
    EXPECT_FLOAT_EQ(style.Colors[ImGuiCol_WindowBg].z, windowBg.z);
    EXPECT_FLOAT_EQ(style.Colors[ImGuiCol_WindowBg].w, windowBg.w);

    EXPECT_FLOAT_EQ(style.WindowRounding, rt.Unwrap().rounding);
    EXPECT_FLOAT_EQ(style.DisabledAlpha, rt.Unwrap().disabledAlpha);
    EXPECT_FLOAT_EQ(style.ItemSpacing.x,
                    rt.Unwrap().spacing[static_cast<std::size_t>(EditorSpacingRole::ItemSpacing)]);
}
