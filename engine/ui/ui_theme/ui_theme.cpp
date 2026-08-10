#include "engine/ui/ui_theme/ui_theme.h"

#include "engine/core/error/error_code.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>

namespace duct::ui_theme {

namespace {

[[nodiscard]] auto Clamp01(float value) noexcept -> float {
    if (value < 0.0F) {
        return 0.0F;
    }
    if (value > 1.0F) {
        return 1.0F;
    }
    return value;
}

[[nodiscard]] auto IsValidColorRole(UiColorRole role) noexcept -> bool {
    return static_cast<std::size_t>(role) < kUiColorRoleCount;
}

[[nodiscard]] auto IsValidMetricRole(UiMetricRole role) noexcept -> bool {
    return static_cast<std::size_t>(role) < kUiMetricRoleCount;
}

[[nodiscard]] auto IsValidFontRole(UiFontRole role) noexcept -> bool {
    return static_cast<std::size_t>(role) < kUiFontRoleCount;
}

auto SourceColor(UiThemeSourceTokens& tokens, UiColorRole role, std::uint8_t r, std::uint8_t g,
                 std::uint8_t b, float alpha = 1.0F) noexcept -> void {
    tokens.colors[static_cast<std::size_t>(role)] = UiSrgb8Color{r, g, b, alpha};
}

[[nodiscard]] auto IsValidAlpha(float alpha) noexcept -> bool {
    return std::isfinite(alpha) && alpha >= 0.0F && alpha <= 1.0F;
}

[[nodiscard]] auto ValidateSource(const UiThemeSourceTokens& source) -> Result<void> {
    for (std::size_t i = 0; i < source.colors.size(); ++i) {
        if (!IsValidAlpha(source.colors[i].a)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ResolveThemeTokens: color alpha is outside [0,1]",
                                     duct::ErrorSubsystem::Editor);
        }
    }
    if (!std::isfinite(source.disabledAlpha) || !IsValidAlpha(source.disabledAlpha)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ResolveThemeTokens: disabled alpha is outside [0,1]",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!std::isfinite(source.modalDimOpacity) || !IsValidAlpha(source.modalDimOpacity)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ResolveThemeTokens: modal dim opacity is outside [0,1]",
                                 duct::ErrorSubsystem::Editor);
    }
    for (std::size_t i = 0; i < source.metrics.size(); ++i) {
        if (!std::isfinite(source.metrics[i]) || source.metrics[i] < 0.0F) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ResolveThemeTokens: metric is negative or non-finite",
                                     duct::ErrorSubsystem::Editor);
        }
    }
    for (const UiFontSpec& font : source.fonts) {
        if (font.family.empty() || font.style.empty() || !std::isfinite(font.sizePx) ||
            font.sizePx <= 0.0F) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ResolveThemeTokens: font specification is incomplete",
                                     duct::ErrorSubsystem::Editor);
        }
    }
    return Result<void>::Ok();
}

} // namespace

auto Srgb8ChannelToLinear(std::uint8_t channel) noexcept -> float {
    const float c = static_cast<float>(channel) / 255.0F;
    if (c <= 0.04045F) {
        return c / 12.92F;
    }
    return std::pow((c + 0.055F) / 1.055F, 2.4F);
}

auto LinearChannelToSrgb8(float linear) noexcept -> std::uint8_t {
    const float c = Clamp01(linear);
    const float srgb = c <= 0.0031308F ? c * 12.92F : 1.055F * std::pow(c, 1.0F / 2.4F) - 0.055F;
    const float scaled = srgb * 255.0F + 0.5F;
    if (scaled <= 0.0F) {
        return 0;
    }
    if (scaled >= 255.0F) {
        return 255;
    }
    return static_cast<std::uint8_t>(scaled);
}

auto MakeLinearColorFromSrgb8(std::uint8_t r, std::uint8_t g, std::uint8_t b, float a) noexcept
    -> duct::math::float4 {
    return duct::math::float4{Srgb8ChannelToLinear(r), Srgb8ChannelToLinear(g),
                              Srgb8ChannelToLinear(b), a};
}

auto LinearColorToSrgb8(const duct::math::float4& linear) noexcept -> UiSrgb8Color {
    return UiSrgb8Color{LinearChannelToSrgb8(linear.x), LinearChannelToSrgb8(linear.y),
                        LinearChannelToSrgb8(linear.z), linear.w};
}

auto MakeEditorGraphiteSource() -> UiThemeSourceTokens {
    using C = UiColorRole;
    using M = UiMetricRole;
    using F = UiFontRole;

    UiThemeSourceTokens tokens{};

    // Formal Editor design tokens are the only visual source of truth. Preview and
    // capture routes consume this source unchanged and have no theme override.
    SourceColor(tokens, C::SurfaceChrome, 0x12, 0x12, 0x12);
    SourceColor(tokens, C::SurfaceCanvas, 0x14, 0x14, 0x14);
    SourceColor(tokens, C::SurfacePanel, 0x20, 0x20, 0x20);
    SourceColor(tokens, C::SurfaceToolbar, 0x1C, 0x1C, 0x1C);
    SourceColor(tokens, C::SurfaceRaised, 0x26, 0x26, 0x26);
    SourceColor(tokens, C::SurfaceRaisedHover, 0x34, 0x34, 0x34);
    SourceColor(tokens, C::SurfaceControl, 0x20, 0x20, 0x20);
    SourceColor(tokens, C::SurfaceControlHover, 0x2A, 0x2A, 0x2A);
    SourceColor(tokens, C::SurfaceInset, 0x17, 0x17, 0x17);
    SourceColor(tokens, C::SurfacePreview, 0x1A, 0x1A, 0x1A);
    SourceColor(tokens, C::SurfaceThumbnail, 0x2E, 0x2E, 0x2E);
    SourceColor(tokens, C::Border, 0x38, 0x38, 0x38);
    SourceColor(tokens, C::BorderStrong, 0x50, 0x50, 0x50);

    SourceColor(tokens, C::TextPrimary, 0xD0, 0xD0, 0xD0);
    SourceColor(tokens, C::TextSecondary, 0xA8, 0xA8, 0xA8);
    SourceColor(tokens, C::TextDisabled, 0x78, 0x78, 0x78);
    SourceColor(tokens, C::TextOnAccent, 0xFF, 0xFF, 0xFF);
    SourceColor(tokens, C::Accent, 0xF5, 0x80, 0x20);
    SourceColor(tokens, C::AccentHovered, 0xFF, 0x9A, 0x3D);
    SourceColor(tokens, C::AccentActive, 0xDB, 0x64, 0x0C);
    SourceColor(tokens, C::Danger, 0x7E, 0x27, 0x2B);
    SourceColor(tokens, C::DangerHovered, 0x97, 0x2F, 0x34);
    SourceColor(tokens, C::DangerActive, 0x6B, 0x20, 0x24);

    SourceColor(tokens, C::Warning, 0xF9, 0xC7, 0x4F);
    SourceColor(tokens, C::WarningHovered, 0xFF, 0xD9, 0x6A);
    SourceColor(tokens, C::WarningActive, 0xDD, 0xAA, 0x35);
    SourceColor(tokens, C::Error, 0xF0, 0x5B, 0x66);
    SourceColor(tokens, C::ErrorHovered, 0xFF, 0x73, 0x7C);
    SourceColor(tokens, C::ErrorActive, 0xD9, 0x4A, 0x55);
    SourceColor(tokens, C::Success, 0x73, 0xD2, 0x8B);
    SourceColor(tokens, C::SuccessHovered, 0x8B, 0xE5, 0xA0);
    SourceColor(tokens, C::SuccessActive, 0x55, 0xB8, 0x73);
    SourceColor(tokens, C::Info, 0x3B, 0x82, 0xC4);
    SourceColor(tokens, C::InfoHovered, 0x55, 0x9B, 0xDA);
    SourceColor(tokens, C::InfoActive, 0x2E, 0x69, 0xA1);

    SourceColor(tokens, C::ScrollbarBackground, 0x0B, 0x0B, 0x0B);
    SourceColor(tokens, C::ScrollbarTrack, 0x20, 0x20, 0x20);
    SourceColor(tokens, C::ScrollbarGrab, 0x46, 0x46, 0x46);
    SourceColor(tokens, C::ScrollbarGrabHovered, 0x5C, 0x5C, 0x5C);
    SourceColor(tokens, C::SurfaceActive, 0x22, 0x22, 0x22);
    SourceColor(tokens, C::SurfaceSelected, 0x33, 0x38, 0x3F);
    SourceColor(tokens, C::SurfacePopup, 0x24, 0x24, 0x24);
    SourceColor(tokens, C::SurfacePopupBorder, 0x50, 0x50, 0x50);
    SourceColor(tokens, C::SurfaceSearch, 0x18, 0x18, 0x18);
    SourceColor(tokens, C::SurfacePathField, 0x18, 0x18, 0x18);
    SourceColor(tokens, C::SurfaceMetadata, 0x18, 0x18, 0x18);
    SourceColor(tokens, C::SurfaceModal, 0x20, 0x20, 0x20);
    SourceColor(tokens, C::SurfaceModalHeader, 0x1C, 0x1C, 0x1C);
    SourceColor(tokens, C::SurfaceModalFooter, 0x1C, 0x1C, 0x1C);
    SourceColor(tokens, C::SurfaceModalSidebar, 0x14, 0x14, 0x14);
    SourceColor(tokens, C::SurfaceModalSidebarInset, 0x0B, 0x0B, 0x0B);
    SourceColor(tokens, C::SurfaceModalAccent, 0x33, 0x38, 0x3F);
    SourceColor(tokens, C::SurfaceModalAccentHovered, 0x41, 0x48, 0x51);
    SourceColor(tokens, C::SurfaceStatusBar, 0x14, 0x14, 0x14);
    SourceColor(tokens, C::NavigationShadow, 0x06, 0x06, 0x06);
    SourceColor(tokens, C::Divider, 0x32, 0x32, 0x32);
    SourceColor(tokens, C::OverlayTransparent, 0x00, 0x00, 0x00, 0.0F);
    SourceColor(tokens, C::OverlayDim, 0x00, 0x00, 0x00, 0.588F);
    SourceColor(tokens, C::TabInactive, 0x2A, 0x2A, 0x2A, 0.55F);
    SourceColor(tokens, C::SettingsButton, 0x2A, 0x2A, 0x2A, 0.7F);
    SourceColor(tokens, C::TagNeutralFill, 0x23, 0x23, 0x23);
    SourceColor(tokens, C::TagNeutralBorder, 0x33, 0x33, 0x33);
    SourceColor(tokens, C::TagNeutralText, 0xA1, 0xAA, 0xA7);
    SourceColor(tokens, C::TagInfoFill, 0x1E, 0x2E, 0x38);
    SourceColor(tokens, C::TagInfoBorder, 0x41, 0x63, 0x78);
    SourceColor(tokens, C::TagInfoText, 0x68, 0xB8, 0xE6);
    SourceColor(tokens, C::TagSuccessFill, 0x1C, 0x30, 0x26);
    SourceColor(tokens, C::TagSuccessBorder, 0x34, 0x59, 0x43);
    SourceColor(tokens, C::TagSuccessText, 0x7E, 0xC9, 0x92);
    SourceColor(tokens, C::TagWarningFill, 0x36, 0x28, 0x17);
    SourceColor(tokens, C::TagWarningBorder, 0x69, 0x44, 0x1A);
    SourceColor(tokens, C::TagWarningText, 0xF5, 0x80, 0x20);
    SourceColor(tokens, C::TagErrorFill, 0x39, 0x1F, 0x1E);
    SourceColor(tokens, C::TagErrorBorder, 0x64, 0x2C, 0x29);
    SourceColor(tokens, C::TagErrorText, 0xF0, 0x5B, 0x66);
    SourceColor(tokens, C::CheckboxOnFill, 0x53, 0x30, 0x16);
    SourceColor(tokens, C::ToggleOnFill, 0x5E, 0x35, 0x16);
    SourceColor(tokens, C::ToggleOffFill, 0x29, 0x29, 0x29);
    SourceColor(tokens, C::Viewport, 0x16, 0x16, 0x16);
    SourceColor(tokens, C::GridMinor, 0x33, 0x33, 0x33, 0.42F);
    SourceColor(tokens, C::GridMajor, 0x42, 0x42, 0x42, 0.72F);
    SourceColor(tokens, C::GizmoX, 0xE1, 0x46, 0x46);
    SourceColor(tokens, C::GizmoY, 0x60, 0xBE, 0x69);
    SourceColor(tokens, C::GizmoZ, 0x46, 0x8A, 0xE1);
    SourceColor(tokens, C::SelectionOutline, 0xF5, 0x80, 0x20);

    tokens.metrics[static_cast<std::size_t>(M::PanelPadding)] = 16.0F;
    tokens.metrics[static_cast<std::size_t>(M::ItemSpacing)] = 8.0F;
    tokens.metrics[static_cast<std::size_t>(M::SectionSpacing)] = 12.0F;
    tokens.metrics[static_cast<std::size_t>(M::ToolbarPadding)] = 8.0F;
    tokens.metrics[static_cast<std::size_t>(M::ControlHeight)] = 32.0F;
    tokens.metrics[static_cast<std::size_t>(M::RowHeight)] = 40.0F;
    tokens.metrics[static_cast<std::size_t>(M::DockTabPadding)] = 8.0F;
    tokens.metrics[static_cast<std::size_t>(M::BorderRadius)] = 4.0F;
    tokens.metrics[static_cast<std::size_t>(M::BorderWidth)] = 1.0F;

    tokens.fonts[static_cast<std::size_t>(F::Title)] = {"Inter", "SemiBold", 28.0F};
    tokens.fonts[static_cast<std::size_t>(F::Heading)] = {"Inter", "Medium", 24.0F};
    tokens.fonts[static_cast<std::size_t>(F::Ui)] = {"Inter", "Regular", 19.0F};
    tokens.fonts[static_cast<std::size_t>(F::Small)] = {"Inter", "Regular", 14.0F};
    tokens.fonts[static_cast<std::size_t>(F::Mono)] = {"JetBrains Mono", "Regular", 13.0F};
    tokens.fonts[static_cast<std::size_t>(F::ResizePresentation)] = {"Inter", "Medium", 16.0F};
    tokens.fonts[static_cast<std::size_t>(F::ChromeTitle)] = {"Inter", "Regular", 13.0F};
    tokens.fonts[static_cast<std::size_t>(F::PanelTitle)] = {"Inter", "Regular", 12.0F};
    tokens.fonts[static_cast<std::size_t>(F::PanelTitleStrong)] = {"Inter", "SemiBold", 12.0F};
    tokens.fonts[static_cast<std::size_t>(F::Body)] = {"Inter", "Regular", 11.0F};
    tokens.fonts[static_cast<std::size_t>(F::Annotation)] = {"Inter", "Regular", 10.0F};
    tokens.disabledAlpha = 0.55F;
    tokens.modalDimOpacity = 0.68F;
    return tokens;
}

auto MakeThemeSource(UiThemeId id) -> Result<UiThemeSourceTokens> {
    switch (id) {
    case UiThemeId::EditorGraphite:
        return Result<UiThemeSourceTokens>::Ok(MakeEditorGraphiteSource());
    }
    return Result<UiThemeSourceTokens>::Err(
        ErrorCode::InvalidData, "MakeThemeSource: unknown UiThemeId", duct::ErrorSubsystem::Editor);
}

auto ResolveThemeTokens(const UiThemeSourceTokens& source, IUiFontResolver& fonts, float userScale,
                        float fontRasterScale) -> Result<UiThemeRuntimeTokens> {
    if (!std::isfinite(userScale) || userScale <= 0.0F || userScale > 8.0F ||
        !std::isfinite(fontRasterScale) || fontRasterScale <= 0.0F || fontRasterScale > 8.0F) {
        return Result<UiThemeRuntimeTokens>::Err(
            ErrorCode::InvalidData,
            "ResolveThemeTokens: user and font raster scales must be in (0,8]",
            duct::ErrorSubsystem::Editor);
    }
    auto valid = ValidateSource(source);
    if (valid.IsErr()) {
        return Result<UiThemeRuntimeTokens>::Err(std::move(valid).TakeError());
    }

    UiThemeRuntimeTokens runtime{};
    for (std::size_t i = 0; i < source.colors.size(); ++i) {
        const UiSrgb8Color& color = source.colors[i];
        runtime.colors[i] = MakeLinearColorFromSrgb8(color.r, color.g, color.b, color.a);
    }
    for (std::size_t i = 0; i < source.metrics.size(); ++i) {
        runtime.metrics[i] = source.metrics[i] * userScale;
    }
    runtime.disabledAlpha = source.disabledAlpha;
    runtime.modalDimOpacity = source.modalDimOpacity;

    for (std::size_t i = 0; i < source.fonts.size(); ++i) {
        UiFontSpec request = source.fonts[i];
        request.sizePx *= fontRasterScale;
        auto resolved = fonts.ResolveFont(request);
        if (resolved.IsErr()) {
            return duct::PropagateError(std::move(resolved).TakeError(),
                                        "ResolveThemeTokens: font role " + std::to_string(i));
        }
        const UiFontBinding binding = resolved.Unwrap();
        if (!binding.handle.IsValid() || !std::isfinite(binding.sizePx) || binding.sizePx <= 0.0F) {
            return Result<UiThemeRuntimeTokens>::Err(
                ErrorCode::InvalidData,
                "ResolveThemeTokens: font resolver returned an invalid opaque binding",
                duct::ErrorSubsystem::Editor);
        }
        runtime.fonts[i] = binding;
        runtime.fonts[i].sizePx = source.fonts[i].sizePx * userScale;
    }
    return Result<UiThemeRuntimeTokens>::Ok(runtime);
}

auto UiThemeRuntimeStore::Apply(const UiThemeRuntimeTokens& tokens) -> Result<void> {
    for (const UiFontBinding& font : tokens.fonts) {
        if (!font.handle.IsValid() || !std::isfinite(font.sizePx) || font.sizePx <= 0.0F) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiThemeRuntimeStore::Apply: invalid font binding",
                                     duct::ErrorSubsystem::Editor);
        }
    }
    if (!std::isfinite(tokens.disabledAlpha) || !IsValidAlpha(tokens.disabledAlpha) ||
        !std::isfinite(tokens.modalDimOpacity) || !IsValidAlpha(tokens.modalDimOpacity)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UiThemeRuntimeStore::Apply: invalid opacity",
                                 duct::ErrorSubsystem::Editor);
    }
    if (revision_ == std::numeric_limits<std::uint64_t>::max()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "UiThemeRuntimeStore::Apply: revision space exhausted",
                                 duct::ErrorSubsystem::Editor);
    }
    tokens_ = tokens;
    hasValue_ = true;
    ++revision_;
    return Result<void>::Ok();
}

void UiThemeRuntimeStore::Reset() noexcept {
    hasValue_ = false;
    tokens_ = UiThemeRuntimeTokens{};
}

auto UiThemeRuntimeStore::Current() const noexcept -> const UiThemeRuntimeTokens* {
    return hasValue_ ? &tokens_ : nullptr;
}

auto UiThemeRuntimeStore::Revision() const noexcept -> std::uint64_t {
    return revision_;
}

auto TryColor(const UiThemeRuntimeStore& store, UiColorRole role) -> Result<duct::math::float4> {
    if (!IsValidColorRole(role)) {
        return Result<duct::math::float4>::Err(
            ErrorCode::InvalidData, "TryColor: invalid UiColorRole", duct::ErrorSubsystem::Editor);
    }
    const UiThemeRuntimeTokens* tokens = store.Current();
    if (tokens == nullptr) {
        return Result<duct::math::float4>::Err(ErrorCode::InvalidData,
                                               "TryColor: theme runtime store is empty",
                                               duct::ErrorSubsystem::Editor);
    }
    return Result<duct::math::float4>::Ok(tokens->colors[static_cast<std::size_t>(role)]);
}

auto TryMetric(const UiThemeRuntimeStore& store, UiMetricRole role) -> Result<float> {
    if (!IsValidMetricRole(role)) {
        return Result<float>::Err(ErrorCode::InvalidData, "TryMetric: invalid UiMetricRole",
                                  duct::ErrorSubsystem::Editor);
    }
    const UiThemeRuntimeTokens* tokens = store.Current();
    if (tokens == nullptr) {
        return Result<float>::Err(ErrorCode::InvalidData, "TryMetric: theme runtime store is empty",
                                  duct::ErrorSubsystem::Editor);
    }
    return Result<float>::Ok(tokens->metrics[static_cast<std::size_t>(role)]);
}

auto TryFont(const UiThemeRuntimeStore& store, UiFontRole role) -> Result<UiFontBinding> {
    if (!IsValidFontRole(role)) {
        return Result<UiFontBinding>::Err(ErrorCode::InvalidData, "TryFont: invalid UiFontRole",
                                          duct::ErrorSubsystem::Editor);
    }
    const UiThemeRuntimeTokens* tokens = store.Current();
    if (tokens == nullptr) {
        return Result<UiFontBinding>::Err(ErrorCode::InvalidData,
                                          "TryFont: theme runtime store is empty",
                                          duct::ErrorSubsystem::Editor);
    }
    return Result<UiFontBinding>::Ok(tokens->fonts[static_cast<std::size_t>(role)]);
}

} // namespace duct::ui_theme
