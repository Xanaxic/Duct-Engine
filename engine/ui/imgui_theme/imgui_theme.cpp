#include "engine/ui/imgui_theme/imgui_theme.h"

#include "engine/core/error/error_code.h"

#include <imgui.h>

#include <string>

namespace duct::imgui_theme {

namespace {

// ImGui color packing: ImGui stores colors as float4 in [0,1]. duct::math::float4
// is RGBA in [0,1] already, so the conversion is a direct copy.
[[nodiscard]] auto ToImGuiColor(const duct::math::float4& c) noexcept -> ImVec4 {
    return ImVec4{c.x, c.y, c.z, c.w};
}

} // namespace

// ---- Stage 1: source token factories ----

auto MakeDuctIndustrialGraphiteSource() -> EditorThemeSourceTokens {
    using R = EditorColorRole;
    using S = EditorSpacingRole;
    using F = EditorFontRole;
    using I = EditorIconRole;

    EditorThemeSourceTokens t{};

    // Duct Industrial Graphite: graphite black, dark gray panels, muted
    // industrial contrast, orange/amber accent, low-glare surfaces.
    const auto color = [&](R role, float r, float g, float b, float a) {
        t.colors[static_cast<std::size_t>(role)] = duct::math::float4{r, g, b, a};
    };

    // Surfaces (linear-grayscale graphite ramp).
    color(R::WindowBg, 0.094F, 0.094F, 0.098F, 1.0F);   // #181819
    color(R::PanelBg, 0.118F, 0.118F, 0.125F, 1.0F);    // #1e1e20
    color(R::PanelBgAlt, 0.141F, 0.141F, 0.149F, 1.0F); // #242426
    color(R::PopupBg, 0.094F, 0.094F, 0.098F, 0.98F);
    color(R::ViewportBg, 0.047F, 0.047F, 0.051F, 1.0F); // #0c0c0d

    // Headers / tabs.
    color(R::Header, 0.165F, 0.165F, 0.173F, 1.0F);
    color(R::HeaderHovered, 0.212F, 0.212F, 0.220F, 1.0F);
    color(R::HeaderActive, 0.247F, 0.247F, 0.255F, 1.0F);
    color(R::Tab, 0.118F, 0.118F, 0.125F, 1.0F);
    color(R::TabHovered, 0.212F, 0.212F, 0.220F, 1.0F);
    color(R::TabActive, 0.165F, 0.165F, 0.173F, 1.0F);

    // Borders.
    color(R::Border, 0.220F, 0.220F, 0.228F, 0.60F);
    color(R::BorderStrong, 0.330F, 0.330F, 0.337F, 1.0F);

    // Text.
    color(R::TextPrimary, 0.847F, 0.847F, 0.855F, 1.0F);
    color(R::TextSecondary, 0.553F, 0.553F, 0.561F, 1.0F);
    color(R::TextDisabled, 0.376F, 0.376F, 0.384F, 1.0F);

    // Accent (amber/orange).
    color(R::Accent, 0.918F, 0.541F, 0.137F, 1.0F); // #eb8a23
    color(R::AccentHovered, 0.965F, 0.620F, 0.196F, 1.0F);
    color(R::AccentActive, 0.835F, 0.475F, 0.094F, 1.0F);

    // Status.
    color(R::Warning, 0.941F, 0.745F, 0.137F, 1.0F);
    color(R::Error, 0.882F, 0.275F, 0.275F, 1.0F);
    color(R::Success, 0.376F, 0.745F, 0.412F, 1.0F);

    // Viewport helpers.
    color(R::GridMinor, 0.220F, 0.220F, 0.228F, 0.45F);
    color(R::GridMajor, 0.330F, 0.330F, 0.337F, 0.75F);

    // Gizmo axes (RGB convention).
    color(R::GizmoX, 0.882F, 0.275F, 0.275F, 1.0F);
    color(R::GizmoY, 0.376F, 0.745F, 0.412F, 1.0F);
    color(R::GizmoZ, 0.275F, 0.541F, 0.882F, 1.0F);

    color(R::SelectionOutline, 0.918F, 0.541F, 0.137F, 0.85F);

    // Spacing (px at 1x dpi).
    t.spacing[static_cast<std::size_t>(S::PanelPadding)] = 10.0F;
    t.spacing[static_cast<std::size_t>(S::ItemSpacing)] = 8.0F;
    t.spacing[static_cast<std::size_t>(S::ToolbarPadding)] = 6.0F;
    t.spacing[static_cast<std::size_t>(S::InspectorRowHeight)] = 22.0F;
    t.spacing[static_cast<std::size_t>(S::DockTabPadding)] = 4.0F;

    // The editor currently uses ImGui's built-in default font for every
    // non-icon text role. Do not name asset fonts here until they are actually
    // loaded into the atlas and resolved by family/style.
    const EditorFontSpec kBuiltInDefaultFont{
        .family = "ImGuiDefault",
        .style = "Regular",
        .sizePx = 13.0F,
    };
    t.fonts[static_cast<std::size_t>(F::Ui)] = kBuiltInDefaultFont;
    t.fonts[static_cast<std::size_t>(F::Mono)] = kBuiltInDefaultFont;
    t.fonts[static_cast<std::size_t>(F::Small)] = kBuiltInDefaultFont;
    // Icon font is intentionally unbound until a real icon font is loaded.
    t.fonts[static_cast<std::size_t>(F::Icon)] =
        EditorFontSpec{.family = "", .style = "", .sizePx = 14.0F};

    // Unfilled icon roles use a non-zero sentinel so forgotten atlas wiring is
    // distinguishable from a valid U+0000 codepoint.
    constexpr char32_t kIconUnfilled = static_cast<char32_t>(-1);
    const auto icon = [&](I role, char32_t cp) { t.icons[static_cast<std::size_t>(role)] = cp; };
    icon(I::Save, kIconUnfilled);
    icon(I::Open, kIconUnfilled);
    icon(I::Search, kIconUnfilled);
    icon(I::Settings, kIconUnfilled);
    icon(I::Play, kIconUnfilled);
    icon(I::Pause, kIconUnfilled);
    icon(I::Stop, kIconUnfilled);
    icon(I::Translate, kIconUnfilled);
    icon(I::Rotate, kIconUnfilled);
    icon(I::Scale, kIconUnfilled);
    icon(I::Asset, kIconUnfilled);
    icon(I::Scene, kIconUnfilled);
    icon(I::Warning, kIconUnfilled);
    icon(I::Error, kIconUnfilled);

    t.rounding = 3.0F;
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

    // Icons: copied unchanged (codepoints are dpi-independent).
    rt.icons = src.icons;

    // Spacing: scaled by dpi.
    for (std::size_t i = 0; i < src.spacing.size(); ++i) {
        rt.spacing[i] = src.spacing[i] * dpiScale;
    }

    // Rounding / border are geometric sizes (px) — scaled by dpi. disabledAlpha
    // is dimensionless and copied unchanged.
    rt.rounding = src.rounding * dpiScale;
    rt.borderSize = src.borderSize * dpiScale;
    rt.disabledAlpha = src.disabledAlpha;

    // Fonts: resolve each role through the resolver. EditorFontRole::Icon may
    // be unbound in E6 (icon font not loaded) — a nullptr binding there is
    // acceptable and is NOT an error. Any other role that fails to resolve is
    // a hard error: no silent fallback to ImGui's default font.
    for (std::size_t i = 0; i < src.fonts.size(); ++i) {
        const auto role = static_cast<EditorFontRole>(i);
        const auto& spec = src.fonts[i];

        // Icon font seam: skip resolution when the spec has no family (E6
        // leaves icon font unbound). A real icon font integration (post-E6)
        // fills the family and resolves normally.
        if (role == EditorFontRole::Icon && spec.family.empty()) {
            rt.fonts[i] = EditorFontBinding{.font = nullptr};
            continue;
        }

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
        rt.fonts[i] = resolved.Unwrap();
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
        style.Colors[slot] = ToImGuiColor(Color(tokens, role));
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
    set(ImGuiCol_ScrollbarBg, R::PanelBg);
    set(ImGuiCol_ScrollbarGrab, R::Border);
    set(ImGuiCol_ScrollbarGrabHovered, R::BorderStrong);
    set(ImGuiCol_ScrollbarGrabActive, R::BorderStrong);
    set(ImGuiCol_CheckMark, R::Accent);
    set(ImGuiCol_SliderGrab, R::Accent);
    set(ImGuiCol_SliderGrabActive, R::AccentActive);
    set(ImGuiCol_Button, R::PanelBgAlt);
    set(ImGuiCol_ButtonHovered, R::HeaderHovered);
    set(ImGuiCol_ButtonActive, R::HeaderActive);
    set(ImGuiCol_FrameBg, R::PanelBgAlt);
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
    style.WindowPadding = ImVec2{Spacing(tokens, EditorSpacingRole::PanelPadding),
                                 Spacing(tokens, EditorSpacingRole::PanelPadding)};
    style.FramePadding = ImVec2{Spacing(tokens, EditorSpacingRole::PanelPadding) * 0.5F,
                                Spacing(tokens, EditorSpacingRole::PanelPadding) * 0.5F};
    style.ItemSpacing = ImVec2{Spacing(tokens, EditorSpacingRole::ItemSpacing),
                               Spacing(tokens, EditorSpacingRole::ItemSpacing)};
    style.ItemInnerSpacing = ImVec2{Spacing(tokens, EditorSpacingRole::ItemSpacing) * 0.5F,
                                    Spacing(tokens, EditorSpacingRole::ItemSpacing) * 0.5F};
    style.IndentSpacing = Spacing(tokens, EditorSpacingRole::ItemSpacing) * 2.0F;
    style.ScrollbarSize = Spacing(tokens, EditorSpacingRole::InspectorRowHeight);
    // GrabMinSize is a hard floor so the scrollbar grab stays grabbable even
    // at tiny content ratios; not theme-driven (it is a usability minimum, not
    // a visual token).
    style.GrabMinSize = 8.0F;

    return Result<void>::Ok();
}

// ---- Pure accessors ----

auto Color(const EditorThemeRuntimeTokens& tokens, EditorColorRole role) -> duct::math::float4 {
    const auto idx = static_cast<std::size_t>(role);
    if (idx >= tokens.colors.size()) {
        return duct::math::float4{0.0F, 0.0F, 0.0F, 0.0F};
    }
    return tokens.colors[idx];
}

auto Spacing(const EditorThemeRuntimeTokens& tokens, EditorSpacingRole role) -> float {
    const auto idx = static_cast<std::size_t>(role);
    if (idx >= tokens.spacing.size()) {
        return 0.0F;
    }
    return tokens.spacing[idx];
}

// ---- Store ----

auto EditorThemeRuntimeStore::Apply(const EditorThemeRuntimeTokens& tokens) -> Result<void> {
    tokens_ = tokens;
    hasValue_ = true;
    return Result<void>::Ok();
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
    return Result<duct::math::float4>::Ok(Color(*current, role));
}

auto TrySpacing(const EditorThemeRuntimeStore& store, EditorSpacingRole role) -> Result<float> {
    const auto* current = store.Current();
    if (current == nullptr) {
        return Result<float>::Err(ErrorCode::InvalidData,
                                  "TrySpacing: theme runtime store is empty");
    }
    return Result<float>::Ok(Spacing(*current, role));
}

} // namespace duct::imgui_theme
