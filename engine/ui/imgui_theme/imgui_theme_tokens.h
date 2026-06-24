#pragma once

// Editor theme token data model — two-layer separation.
//
// Source tokens (EditorThemeSourceTokens): pure data, serializable, no runtime
// handles. This is what a user theme file would deserialize into.
//
// Runtime tokens (EditorThemeRuntimeTokens): produced by ResolveThemeTokens from
// source tokens + a font resolver + dpi scale. Contains ImFont* bindings that
// are only valid within the live ImGui context / font atlas lifetime. Must not
// be persisted.
//
// Industrial theming is data-driven: a theme is a filled token table, not a
// scatter of `case Role: return color` in a .cpp. The built-in theme factory
// (MakeDuctIndustrialGraphiteSource) is just a function that fills the table.

#include "engine/core/math/vec4.h"

#include <array>
#include <string>

// Forward-declared to keep source-token header free of ImGui dependency.
// EditorFontBinding (which holds ImFont*) is defined in imgui_theme.h alongside
// the runtime tokens, so that this header stays ImGui-free and serializable.
struct ImFont;

namespace duct::imgui_theme {

// ---- Role enums + sentinel counts ----
//
// Each enum has a matching kEditor<Role>Count sentinel so std::array table
// lengths stay in sync with the enum. Omitting a sentinel risks silent
// out-of-bounds or unfilled roles.

enum class EditorColorRole {
    WindowBg,
    PanelBg,
    PanelBgAlt,
    PopupBg,
    Header,
    HeaderHovered,
    HeaderActive,
    Tab,
    TabHovered,
    TabActive,
    Border,
    BorderStrong,
    TextPrimary,
    TextSecondary,
    TextDisabled,
    Accent,
    AccentHovered,
    AccentActive,
    Warning,
    Error,
    Success,
    ViewportBg,
    GridMinor,
    GridMajor,
    GizmoX,
    GizmoY,
    GizmoZ,
    SelectionOutline,
};
constexpr std::size_t kEditorColorRoleCount =
    static_cast<std::size_t>(EditorColorRole::SelectionOutline) + 1;

enum class EditorSpacingRole {
    PanelPadding,
    ItemSpacing,
    ToolbarPadding,
    InspectorRowHeight,
    DockTabPadding,
};
constexpr std::size_t kEditorSpacingRoleCount =
    static_cast<std::size_t>(EditorSpacingRole::DockTabPadding) + 1;

enum class EditorFontRole {
    Ui,
    Mono,
    Small,
    Icon,
};
constexpr std::size_t kEditorFontRoleCount = static_cast<std::size_t>(EditorFontRole::Icon) + 1;

enum class EditorIconRole {
    Save,
    Open,
    Search,
    Settings,
    Play,
    Pause,
    Stop,
    Translate,
    Rotate,
    Scale,
    Asset,
    Scene,
    Warning,
    Error,
};
constexpr std::size_t kEditorIconRoleCount =
    static_cast<std::size_t>(EditorIconRole::Error) + 1;

// ---- Source-layer font spec (serializable, no ImFont*) ----

/// Font request at the source (serializable) layer. The font atlas owner
/// matches family/style against its loaded fonts and produces an
/// EditorFontBinding at resolve time.
struct EditorFontSpec {
    std::string family;        // e.g. "Inter", "Roboto Mono"
    std::string style;         // e.g. "Regular", "Bold" — matched by the
                               // IEditorFontResolver implementer against its
                               // loaded font styles. E6's resolver may ignore
                               // this field if the atlas only loads one style
                               // per family; post-E6 atlas owners use it to
                               // pick the correct ImFont*.
    float sizePx = 0.0F;
};

// ---- Source tokens (serializable, pure data, no runtime handles) ----

struct EditorThemeSourceTokens {
    std::array<math::float4, kEditorColorRoleCount> colors{};
    std::array<float, kEditorSpacingRoleCount> spacing{};
    std::array<char32_t, kEditorIconRoleCount> icons{};
    std::array<EditorFontSpec, kEditorFontRoleCount> fonts{};
    float rounding = 0.0F;
    float borderSize = 1.0F;
    float disabledAlpha = 0.5F;
};

} // namespace duct::imgui_theme
