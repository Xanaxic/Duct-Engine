#include "engine/ui/imgui_theme/imgui_theme.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/error_code.h"

#include <imgui.h>

#include <cmath>
#include <cstdint>
#include <string>

namespace duct::imgui_theme {

namespace {

// ImGui color packing: ImGui stores colors as float4 in [0,1]. duct::math::float4
// is RGBA in [0,1] already, so the conversion is a direct copy.
[[nodiscard]] auto ToImGuiColor(const duct::math::float4& c) noexcept -> ImVec4 {
    return ImVec4{c.x, c.y, c.z, c.w};
}

[[nodiscard]] auto IsColorRoleValid(EditorColorRole role) noexcept -> bool {
    return static_cast<std::size_t>(role) < kEditorColorRoleCount;
}

[[nodiscard]] auto IsSpacingRoleValid(EditorSpacingRole role) noexcept -> bool {
    return static_cast<std::size_t>(role) < kEditorSpacingRoleCount;
}

[[nodiscard]] auto UncheckedColor(const EditorThemeRuntimeTokens& tokens, EditorColorRole role)
    -> duct::math::float4 {
    DUCT_ASSERT(IsColorRoleValid(role), "UncheckedColor requires a valid editor color role");
    return tokens.colors[static_cast<std::size_t>(role)];
}

[[nodiscard]] auto UncheckedSpacing(const EditorThemeRuntimeTokens& tokens, EditorSpacingRole role)
    -> float {
    DUCT_ASSERT(IsSpacingRoleValid(role), "UncheckedSpacing requires a valid editor spacing role");
    return tokens.spacing[static_cast<std::size_t>(role)];
}

[[nodiscard]] auto Clamp01(float value) noexcept -> float {
    if (value < 0.0F) {
        return 0.0F;
    }
    if (value > 1.0F) {
        return 1.0F;
    }
    return value;
}

} // namespace

// ---- Color space helpers ----

auto Srgb8ChannelToLinear(std::uint8_t channel) noexcept -> float {
    const float c = static_cast<float>(channel) / 255.0F;
    if (c <= 0.04045F) {
        return c / 12.92F;
    }
    return std::pow((c + 0.055F) / 1.055F, 2.4F);
}

auto LinearChannelToSrgb8(float linear) noexcept -> std::uint8_t {
    const float c = Clamp01(linear);
    float srgb = 0.0F;
    if (c <= 0.0031308F) {
        srgb = c * 12.92F;
    } else {
        srgb = 1.055F * std::pow(c, 1.0F / 2.4F) - 0.055F;
    }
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

auto LinearColorToSrgb8(const duct::math::float4& linear) noexcept -> EditorSrgb8Color {
    return EditorSrgb8Color{
        .r = LinearChannelToSrgb8(linear.x),
        .g = LinearChannelToSrgb8(linear.y),
        .b = LinearChannelToSrgb8(linear.z),
        .a = linear.w,
    };
}

// ---- Stage 1: source token factories ----

auto MakeDuctIndustrialGraphiteSource() -> EditorThemeSourceTokens {
    using R = EditorColorRole;
    using S = EditorSpacingRole;
    using F = EditorFontRole;
    EditorThemeSourceTokens t{};

    // Duct Industrial Graphite: near-black graphite base, layered charcoal panels,
    // strong duct-orange accent, low-glare surfaces.
    // Authoring values are sRGB8/hex; runtime storage is linear float4.
    const auto colorSrgb8 = [&](R role, std::uint8_t r, std::uint8_t g, std::uint8_t b, float a) {
        t.colors[static_cast<std::size_t>(role)] = MakeLinearColorFromSrgb8(r, g, b, a);
    };

    // Surfaces (near-black graphite ramp, target sRGB).
    colorSrgb8(R::WindowBg, 0x09, 0x0B, 0x0C, 1.0F);
    colorSrgb8(R::PanelBg, 0x0E, 0x11, 0x13, 1.0F);
    colorSrgb8(R::PanelBgAlt, 0x15, 0x19, 0x1C, 1.0F);
    colorSrgb8(R::PopupBg, 0x0B, 0x0D, 0x0F, 0.98F);
    colorSrgb8(R::ViewportBg, 0x05, 0x06, 0x07, 1.0F);

    // Headers / tabs.
    colorSrgb8(R::Header, 0x15, 0x19, 0x1C, 1.0F);
    colorSrgb8(R::HeaderHovered, 0x20, 0x26, 0x2A, 1.0F);
    colorSrgb8(R::HeaderActive, 0x28, 0x2F, 0x34, 1.0F);
    colorSrgb8(R::Tab, 0x0E, 0x11, 0x13, 1.0F);
    colorSrgb8(R::TabHovered, 0x20, 0x26, 0x2A, 1.0F);
    colorSrgb8(R::TabActive, 0x15, 0x19, 0x1C, 1.0F);

    // Borders.
    colorSrgb8(R::Border, 0x1E, 0x23, 0x26, 0.86F);
    colorSrgb8(R::BorderStrong, 0x33, 0x3A, 0x3F, 1.0F);

    // Text.
    colorSrgb8(R::TextPrimary, 0xDC, 0xE1, 0xDF, 1.0F);
    colorSrgb8(R::TextSecondary, 0xA1, 0xAA, 0xA7, 1.0F);
    colorSrgb8(R::TextDisabled, 0x5F, 0x66, 0x64, 1.0F);

    // Accent (duct orange).
    colorSrgb8(R::Accent, 0xF5, 0x80, 0x20, 1.0F);
    colorSrgb8(R::AccentHovered, 0xFF, 0x9A, 0x3D, 1.0F);
    colorSrgb8(R::AccentActive, 0xDB, 0x64, 0x0C, 1.0F);

    // Status.
    colorSrgb8(R::Warning, 0xF9, 0xC7, 0x4F, 1.0F);
    colorSrgb8(R::WarningHovered, 0xFF, 0xD9, 0x6A, 1.0F);
    colorSrgb8(R::WarningActive, 0xDD, 0xAA, 0x35, 1.0F);
    colorSrgb8(R::Error, 0xF0, 0x5B, 0x66, 1.0F);
    colorSrgb8(R::ErrorHovered, 0xFF, 0x73, 0x7C, 1.0F);
    colorSrgb8(R::ErrorActive, 0xD9, 0x4A, 0x55, 1.0F);
    colorSrgb8(R::Success, 0x73, 0xD2, 0x8B, 1.0F);
    colorSrgb8(R::SuccessHovered, 0x8B, 0xE5, 0xA0, 1.0F);
    colorSrgb8(R::SuccessActive, 0x55, 0xB8, 0x73, 1.0F);

    // Viewport helpers.
    colorSrgb8(R::GridMinor, 0x1E, 0x23, 0x26, 0.42F);
    colorSrgb8(R::GridMajor, 0x33, 0x3A, 0x3F, 0.72F);

    // Gizmo axes (RGB convention).
    colorSrgb8(R::GizmoX, 0xE1, 0x46, 0x46, 1.0F);
    colorSrgb8(R::GizmoY, 0x60, 0xBE, 0x69, 1.0F);
    colorSrgb8(R::GizmoZ, 0x46, 0x8A, 0xE1, 1.0F);

    colorSrgb8(R::SelectionOutline, 0xF5, 0x80, 0x20, 1.0F);

    // Info (neutral tech-stack blue, e.g. C++/Vulkan/WPF badges).
    colorSrgb8(R::Info, 0x3B, 0x82, 0xC4, 1.0F);
    colorSrgb8(R::InfoHovered, 0x55, 0x9B, 0xDA, 1.0F);
    colorSrgb8(R::InfoActive, 0x2E, 0x69, 0xA1, 1.0F);

    // Spacing (px at 1x dpi).
    t.spacing[static_cast<std::size_t>(S::PanelPadding)] = 10.0F;
    t.spacing[static_cast<std::size_t>(S::ItemSpacing)] = 8.0F;
    t.spacing[static_cast<std::size_t>(S::ToolbarPadding)] = 6.0F;
    t.spacing[static_cast<std::size_t>(S::InspectorRowHeight)] = 22.0F;
    t.spacing[static_cast<std::size_t>(S::DockTabPadding)] = 4.0F;

    t.fonts[static_cast<std::size_t>(F::Title)] = EditorFontSpec{
        .family = "Inter",
        .style = "SemiBold",
        .sizePx = 18.0F,
    };
    t.fonts[static_cast<std::size_t>(F::Heading)] = EditorFontSpec{
        .family = "Inter",
        .style = "Medium",
        .sizePx = 15.0F,
    };
    t.fonts[static_cast<std::size_t>(F::Ui)] = EditorFontSpec{
        .family = "Inter",
        .style = "Regular",
        .sizePx = 14.0F,
    };
    t.fonts[static_cast<std::size_t>(F::Small)] = EditorFontSpec{
        .family = "Inter",
        .style = "Regular",
        .sizePx = 12.0F,
    };
    t.fonts[static_cast<std::size_t>(F::Mono)] = EditorFontSpec{
        .family = "JetBrains Mono",
        .style = "Regular",
        .sizePx = 13.0F,
    };
    t.rounding = 1.0F;
    t.borderSize = 1.0F;
    t.disabledAlpha = 0.55F;

    return t;
}

auto MakeThemeSource(EditorThemeId id) -> Result<EditorThemeSourceTokens> {
    switch (id) {
    case EditorThemeId::DuctIndustrialGraphite:
        return Result<EditorThemeSourceTokens>::Ok(MakeDuctIndustrialGraphiteSource());
    }
    return Result<EditorThemeSourceTokens>::Err(ErrorCode::InvalidData,
                                                "MakeThemeSource: unknown EditorThemeId");
}

// ---- Stage 2: resolve runtime tokens ----

auto ResolveThemeTokens(const EditorThemeSourceTokens& src, IEditorFontResolver& fonts,
                        float dpiScale) -> Result<EditorThemeRuntimeTokens> {
    if (dpiScale <= 0.0F || dpiScale > 8.0F) {
        return Result<EditorThemeRuntimeTokens>::Err(
            ErrorCode::InvalidData, "ResolveThemeTokens: dpiScale out of range (0,8]");
    }

    EditorThemeRuntimeTokens rt{};

    // Colors: copied unchanged (no colorspace conversion at resolve time).
    rt.colors = src.colors;

    // Spacing: scaled by dpi.
    for (std::size_t i = 0; i < src.spacing.size(); ++i) {
        rt.spacing[i] = src.spacing[i] * dpiScale;
    }

    // Rounding / border are geometric sizes (px) — scaled by dpi. disabledAlpha
    // is dimensionless and copied unchanged.
    rt.rounding = src.rounding * dpiScale;
    rt.borderSize = src.borderSize * dpiScale;
    rt.disabledAlpha = src.disabledAlpha;

    // Fonts: resolve each role through the resolver. Any role that fails to
    // resolve is a hard error: no silent fallback to ImGui's default font.
    for (std::size_t i = 0; i < src.fonts.size(); ++i) {
        const auto& spec = src.fonts[i];

        // Scale font size by dpi for the resolver request.
        EditorFontSpec scaledSpec = spec;
        scaledSpec.sizePx = spec.sizePx * dpiScale;

        auto resolved = fonts.ResolveFont(scaledSpec);
        if (resolved.IsErr()) {
            return Result<EditorThemeRuntimeTokens>::Err(
                resolved.GetError(),
                std::string("ResolveThemeTokens: failed to resolve font role ") +
                    std::to_string(i) + ": " + std::string(resolved.GetMessage()));
        }
        EditorFontBinding binding = resolved.Unwrap();
        binding.sizePx = scaledSpec.sizePx;
        rt.fonts[i] = binding;
    }

    return Result<EditorThemeRuntimeTokens>::Ok(rt);
}

// ---- Stage 3: write ImGuiStyle ----

auto ApplyThemeToImGuiStyle(const EditorThemeRuntimeTokens& tokens) -> Result<void> {
    ImGuiContext* ctx = ImGui::GetCurrentContext();
    if (ctx == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ApplyThemeToImGuiStyle: no current ImGui context");
    }

    ImGuiStyle& style = ImGui::GetStyle();

    // Map color roles onto ImGuiStyle color slots. Roles without a direct
    // ImGui slot (Grid/Gizmo/Viewport/Selection) are not written here — they
    // are read by grid/gizmo via the store accessors, not via ImGuiStyle.
    using R = EditorColorRole;
    const auto set = [&](ImGuiCol slot, R role) {
        style.Colors[slot] = ToImGuiColor(UncheckedColor(tokens, role));
    };

    set(ImGuiCol_WindowBg, R::WindowBg);
    set(ImGuiCol_ChildBg, R::PanelBg);
    set(ImGuiCol_PopupBg, R::PopupBg);
    set(ImGuiCol_Border, R::Border);
    set(ImGuiCol_BorderShadow, R::Border);
    set(ImGuiCol_Text, R::TextPrimary);
    set(ImGuiCol_TextDisabled, R::TextDisabled);
    set(ImGuiCol_Header, R::Header);
    set(ImGuiCol_HeaderHovered, R::HeaderHovered);
    set(ImGuiCol_HeaderActive, R::HeaderActive);
    set(ImGuiCol_Tab, R::Tab);
    set(ImGuiCol_TabHovered, R::TabHovered);
    set(ImGuiCol_TabActive, R::TabActive);
    set(ImGuiCol_TitleBg, R::PanelBg);
    set(ImGuiCol_TitleBgActive, R::PanelBgAlt);
    set(ImGuiCol_TitleBgCollapsed, R::PanelBg);
    set(ImGuiCol_MenuBarBg, R::PanelBg);
    set(ImGuiCol_ScrollbarBg, R::WindowBg);
    set(ImGuiCol_ScrollbarGrab, R::Border);
    set(ImGuiCol_ScrollbarGrabHovered, R::BorderStrong);
    set(ImGuiCol_ScrollbarGrabActive, R::BorderStrong);
    set(ImGuiCol_CheckMark, R::Accent);
    set(ImGuiCol_SliderGrab, R::Accent);
    set(ImGuiCol_SliderGrabActive, R::AccentActive);
    set(ImGuiCol_Button, R::PanelBgAlt);
    set(ImGuiCol_ButtonHovered, R::HeaderHovered);
    set(ImGuiCol_ButtonActive, R::HeaderActive);
    set(ImGuiCol_FrameBg, R::PanelBg);
    set(ImGuiCol_FrameBgHovered, R::HeaderHovered);
    set(ImGuiCol_FrameBgActive, R::HeaderActive);
    set(ImGuiCol_Separator, R::Border);
    set(ImGuiCol_SeparatorHovered, R::BorderStrong);
    set(ImGuiCol_SeparatorActive, R::BorderStrong);
    set(ImGuiCol_ResizeGrip, R::Border);
    set(ImGuiCol_ResizeGripHovered, R::BorderStrong);
    set(ImGuiCol_ResizeGripActive, R::Accent);
    set(ImGuiCol_DockingPreview, R::Accent);
    set(ImGuiCol_DockingEmptyBg, R::ViewportBg);
    set(ImGuiCol_PlotLines, R::Accent);
    set(ImGuiCol_PlotHistogram, R::Accent);
    set(ImGuiCol_TableHeaderBg, R::PanelBg);
    set(ImGuiCol_TableBorderStrong, R::BorderStrong);
    set(ImGuiCol_TableBorderLight, R::Border);
    set(ImGuiCol_TableRowBg, R::WindowBg);
    set(ImGuiCol_TableRowBgAlt, R::PanelBgAlt);
    set(ImGuiCol_TextSelectedBg, R::Accent);
    set(ImGuiCol_DragDropTarget, R::Accent);
    set(ImGuiCol_NavHighlight, R::Accent);
    set(ImGuiCol_NavWindowingHighlight, R::Accent);
    set(ImGuiCol_NavWindowingDimBg, R::WindowBg);
    set(ImGuiCol_ModalWindowDimBg, R::WindowBg);

    // Geometry.
    style.WindowRounding = tokens.rounding;
    style.ChildRounding = tokens.rounding;
    style.PopupRounding = tokens.rounding;
    style.FrameRounding = tokens.rounding;
    style.ScrollbarRounding = tokens.rounding;
    style.GrabRounding = tokens.rounding;
    style.TabRounding = tokens.rounding;

    style.WindowBorderSize = tokens.borderSize;
    style.ChildBorderSize = tokens.borderSize;
    style.PopupBorderSize = tokens.borderSize;
    // Frame and tab borders are intentionally 0 for a flat modern UI — the
    // theme expresses "has border" via Window/Child/Popup only. If per-element
    // border control is needed later, add dedicated roles rather than reusing
    // borderSize here.
    style.FrameBorderSize = 0.0F;
    style.TabBorderSize = 0.0F;

    style.DisabledAlpha = tokens.disabledAlpha;

    // Spacing.
    style.WindowPadding = ImVec2{UncheckedSpacing(tokens, EditorSpacingRole::PanelPadding),
                                 UncheckedSpacing(tokens, EditorSpacingRole::PanelPadding)};
    style.FramePadding = ImVec2{UncheckedSpacing(tokens, EditorSpacingRole::PanelPadding) * 0.5F,
                                UncheckedSpacing(tokens, EditorSpacingRole::PanelPadding) * 0.5F};
    style.ItemSpacing = ImVec2{UncheckedSpacing(tokens, EditorSpacingRole::ItemSpacing),
                               UncheckedSpacing(tokens, EditorSpacingRole::ItemSpacing)};
    style.ItemInnerSpacing =
        ImVec2{UncheckedSpacing(tokens, EditorSpacingRole::ItemSpacing) * 0.5F,
               UncheckedSpacing(tokens, EditorSpacingRole::ItemSpacing) * 0.5F};
    style.IndentSpacing = UncheckedSpacing(tokens, EditorSpacingRole::ItemSpacing) * 2.0F;
    style.ScrollbarSize = UncheckedSpacing(tokens, EditorSpacingRole::InspectorRowHeight);
    // GrabMinSize is a hard floor so the scrollbar grab stays grabbable even
    // at tiny content ratios; not theme-driven (it is a usability minimum, not
    // a visual token).
    style.GrabMinSize = 8.0F;

    return Result<void>::Ok();
}

// ---- Store ----

auto EditorThemeRuntimeStore::Apply(const EditorThemeRuntimeTokens& tokens) -> Result<void> {
    tokens_ = tokens;
    hasValue_ = true;
    return Result<void>::Ok();
}

void EditorThemeRuntimeStore::Reset() noexcept {
    hasValue_ = false;
    tokens_ = EditorThemeRuntimeTokens{};
}

auto EditorThemeRuntimeStore::Current() const noexcept -> const EditorThemeRuntimeTokens* {
    return hasValue_ ? &tokens_ : nullptr;
}

// ---- Service accessors ----

auto TryColor(const EditorThemeRuntimeStore& store, EditorColorRole role)
    -> Result<duct::math::float4> {
    const auto* current = store.Current();
    if (current == nullptr) {
        return Result<duct::math::float4>::Err(ErrorCode::InvalidData,
                                               "TryColor: theme runtime store is empty");
    }
    if (!IsColorRoleValid(role)) {
        return Result<duct::math::float4>::Err(ErrorCode::InvalidData,
                                               "TryColor: color role is out of range");
    }
    return Result<duct::math::float4>::Ok(UncheckedColor(*current, role));
}

auto TrySpacing(const EditorThemeRuntimeStore& store, EditorSpacingRole role) -> Result<float> {
    const auto* current = store.Current();
    if (current == nullptr) {
        return Result<float>::Err(ErrorCode::InvalidData,
                                  "TrySpacing: theme runtime store is empty");
    }
    if (!IsSpacingRoleValid(role)) {
        return Result<float>::Err(ErrorCode::InvalidData,
                                  "TrySpacing: spacing role is out of range");
    }
    return Result<float>::Ok(UncheckedSpacing(*current, role));
}

} // namespace duct::imgui_theme
