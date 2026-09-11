#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <cstdint>

namespace duct::editor::project_manager {

using Color = std::uint32_t;

struct SurfaceColors {
    Color chrome = 0;
    Color canvas = 0;
    Color navigation = 0;
    Color toolbar = 0;
    Color panel = 0;
    Color inset = 0;
    Color cardHover = 0;
    Color control = 0;
    Color controlHover = 0;
    Color border = 0;
    Color borderStrong = 0;
    Color text = 0;
    Color secondary = 0;
    Color muted = 0;
    Color textOnAccent = 0;
    Color accent = 0;
    Color accentHover = 0;
    Color error = 0;
    Color danger = 0;
    Color dangerHover = 0;
    Color surfaceActive = 0;
    Color surfaceSelected = 0;
    Color popup = 0;
    Color popupBorder = 0;
    Color search = 0;
    Color pathField = 0;
    Color metadata = 0;
    Color thumbnail = 0;
    Color modal = 0;
    Color modalSidebar = 0;
    Color modalSidebarInset = 0;
    Color modalAccent = 0;
    Color modalAccentHover = 0;
    Color statusBar = 0;
    Color navigationShadow = 0;
    Color divider = 0;
    Color transparentOverlay = 0;
    Color dimOverlay = 0;
    Color tabInactive = 0;
    Color settingsButton = 0;
    Color scrollbarTrack = 0;
    Color scrollbarGrab = 0;
    Color tagNeutralFill = 0;
    Color tagNeutralBorder = 0;
    Color tagNeutralText = 0;
    Color tagInfoFill = 0;
    Color tagInfoBorder = 0;
    Color tagInfoText = 0;
    Color tagSuccessFill = 0;
    Color tagSuccessBorder = 0;
    Color tagSuccessText = 0;
    Color tagWarningFill = 0;
    Color tagWarningBorder = 0;
    Color tagWarningText = 0;
    Color tagErrorFill = 0;
    Color tagErrorBorder = 0;
    Color tagErrorText = 0;
    Color toggleOnFill = 0;
    Color toggleOffFill = 0;
};

[[nodiscard]] auto ResolveSurfaceColors(const ui_theme::RuntimeStore& theme)
    -> Result<SurfaceColors>;
[[nodiscard]] auto ResolveSurfaceColors(const dgui::Context& context) -> Result<SurfaceColors>;

} // namespace duct::editor::project_manager
