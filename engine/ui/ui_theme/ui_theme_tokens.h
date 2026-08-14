#pragma once

// Duct-owned editor theme data.  This header deliberately contains only
// serializable source values and opaque runtime handles; native drawing types
// belong to the backend/DGUI implementation, never to the theme contract.

#include "engine/core/math/vec4.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace duct::ui_theme {

enum class UiColorRole {
    SurfaceChrome,
    SurfaceCanvas,
    SurfacePanel,
    SurfaceToolbar,
    SurfaceRaised,
    SurfaceRaisedHover,
    SurfaceControl,
    SurfaceControlHover,
    SurfaceInset,
    SurfacePreview,
    SurfaceThumbnail,
    Border,
    BorderStrong,
    TextPrimary,
    TextSecondary,
    TextDisabled,
    TextOnAccent,
    Accent,
    AccentHovered,
    AccentActive,
    Danger,
    DangerHovered,
    DangerActive,
    Warning,
    WarningHovered,
    WarningActive,
    Error,
    ErrorHovered,
    ErrorActive,
    Success,
    SuccessHovered,
    SuccessActive,
    Info,
    InfoHovered,
    InfoActive,
    ScrollbarBackground,
    ScrollbarTrack,
    ScrollbarGrab,
    ScrollbarGrabHovered,
    SurfaceActive,
    SurfaceSelected,
    SurfacePopup,
    SurfacePopupBorder,
    SurfaceSearch,
    SurfacePathField,
    SurfaceMetadata,
    SurfaceModal,
    SurfaceModalHeader,
    SurfaceModalFooter,
    SurfaceModalSidebar,
    SurfaceModalSidebarInset,
    SurfaceModalAccent,
    SurfaceModalAccentHovered,
    SurfaceStatusBar,
    NavigationShadow,
    Divider,
    OverlayTransparent,
    OverlayDim,
    TabInactive,
    SettingsButton,
    TagNeutralFill,
    TagNeutralBorder,
    TagNeutralText,
    TagInfoFill,
    TagInfoBorder,
    TagInfoText,
    TagSuccessFill,
    TagSuccessBorder,
    TagSuccessText,
    TagWarningFill,
    TagWarningBorder,
    TagWarningText,
    TagErrorFill,
    TagErrorBorder,
    TagErrorText,
    CheckboxOnFill,
    ToggleOnFill,
    ToggleOffFill,
    Viewport,
    GridMinor,
    GridMajor,
    GizmoX,
    GizmoY,
    GizmoZ,
    SelectionOutline,
};
constexpr std::size_t kUiColorRoleCount =
    static_cast<std::size_t>(UiColorRole::SelectionOutline) + 1;

enum class UiMetricRole {
    PanelPadding,
    ItemSpacing,
    SectionSpacing,
    ToolbarPadding,
    ControlHeight,
    RowHeight,
    DockTabPadding,
    BorderRadius,
    BorderWidth,
};
constexpr std::size_t kUiMetricRoleCount = static_cast<std::size_t>(UiMetricRole::BorderWidth) + 1;

enum class UiFontRole {
    Title,
    Heading,
    Ui,
    Small,
    Mono,
    ResizePresentation,
    ChromeTitle,
    PanelTitle,
    PanelTitleStrong,
    Body,
    Annotation,
};
constexpr std::size_t kUiFontRoleCount = static_cast<std::size_t>(UiFontRole::Annotation) + 1;

enum class UiThemeId {
    EditorGraphite,
};

struct UiSrgb8Color {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    float a = 1.0F;
};

struct UiFontSpec {
    std::string family;
    std::string style;
    float sizePx = 0.0F;
};

// A font handle is assigned by the backend/font-atlas owner.  The theme and
// DGUI can carry it across layers without knowing the native font object.
struct UiFontHandle {
    std::uint32_t slot = 0;
    std::uint32_t generation = 0;

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool {
        return slot != 0 && generation != 0;
    }
    friend constexpr auto operator==(UiFontHandle, UiFontHandle) noexcept -> bool = default;
};

// The key is an implementation bridge between the backend-owned font registry
// and DGUI's private native-font lookup.  It deliberately identifies a
// logical slot/generation pair, never an ImGui atlas index.
[[nodiscard]] inline auto UiFontHandleKey(UiFontHandle handle) -> std::string {
    return "duct.font:" + std::to_string(handle.slot) + ":" + std::to_string(handle.generation);
}

struct UiFontBinding {
    UiFontHandle handle{};
    // Logical draw size: authored size * user scale. The backend-owned font source carries
    // framebuffer scale separately as rasterizer density; DGUI never requests a second size.
    float sizePx = 0.0F;
};

// Source tokens retain exact sRGB authoring values.  They are independent of
// DPI, live contexts, native pointers, GPU resources, and application state.
struct UiThemeSourceTokens {
    std::array<UiSrgb8Color, kUiColorRoleCount> colors{};
    std::array<float, kUiMetricRoleCount> metrics{};
    std::array<UiFontSpec, kUiFontRoleCount> fonts{};
    float disabledAlpha = 0.5F;
    float modalDimOpacity = 0.68F;
};

// Runtime tokens contain linear colors, user-scaled logical metrics, and
// opaque font bindings whose sizePx is also expressed in logical units.
struct UiThemeRuntimeTokens {
    std::array<duct::math::float4, kUiColorRoleCount> colors{};
    std::array<float, kUiMetricRoleCount> metrics{};
    std::array<UiFontBinding, kUiFontRoleCount> fonts{};
    float disabledAlpha = 0.5F;
    float modalDimOpacity = 0.68F;
};

} // namespace duct::ui_theme
