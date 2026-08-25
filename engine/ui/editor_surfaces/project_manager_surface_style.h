#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <cstdint>

namespace duct::editor {

using ProjectManagerColor = std::uint32_t;

struct ProjectManagerSurfaceColors {
    ProjectManagerColor chrome = 0;
    ProjectManagerColor canvas = 0;
    ProjectManagerColor navigation = 0;
    ProjectManagerColor toolbar = 0;
    ProjectManagerColor panel = 0;
    ProjectManagerColor inset = 0;
    ProjectManagerColor cardHover = 0;
    ProjectManagerColor control = 0;
    ProjectManagerColor controlHover = 0;
    ProjectManagerColor border = 0;
    ProjectManagerColor borderStrong = 0;
    ProjectManagerColor text = 0;
    ProjectManagerColor secondary = 0;
    ProjectManagerColor muted = 0;
    ProjectManagerColor textOnAccent = 0;
    ProjectManagerColor accent = 0;
    ProjectManagerColor accentHover = 0;
    ProjectManagerColor error = 0;
    ProjectManagerColor danger = 0;
    ProjectManagerColor dangerHover = 0;
    ProjectManagerColor surfaceActive = 0;
    ProjectManagerColor surfaceSelected = 0;
    ProjectManagerColor popup = 0;
    ProjectManagerColor popupBorder = 0;
    ProjectManagerColor search = 0;
    ProjectManagerColor pathField = 0;
    ProjectManagerColor metadata = 0;
    ProjectManagerColor thumbnail = 0;
    ProjectManagerColor modal = 0;
    ProjectManagerColor modalSidebar = 0;
    ProjectManagerColor modalSidebarInset = 0;
    ProjectManagerColor modalAccent = 0;
    ProjectManagerColor modalAccentHover = 0;
    ProjectManagerColor statusBar = 0;
    ProjectManagerColor navigationShadow = 0;
    ProjectManagerColor divider = 0;
    ProjectManagerColor transparentOverlay = 0;
    ProjectManagerColor dimOverlay = 0;
    ProjectManagerColor tabInactive = 0;
    ProjectManagerColor settingsButton = 0;
    ProjectManagerColor scrollbarTrack = 0;
    ProjectManagerColor scrollbarGrab = 0;
    ProjectManagerColor tagNeutralFill = 0;
    ProjectManagerColor tagNeutralBorder = 0;
    ProjectManagerColor tagNeutralText = 0;
    ProjectManagerColor tagInfoFill = 0;
    ProjectManagerColor tagInfoBorder = 0;
    ProjectManagerColor tagInfoText = 0;
    ProjectManagerColor tagSuccessFill = 0;
    ProjectManagerColor tagSuccessBorder = 0;
    ProjectManagerColor tagSuccessText = 0;
    ProjectManagerColor tagWarningFill = 0;
    ProjectManagerColor tagWarningBorder = 0;
    ProjectManagerColor tagWarningText = 0;
    ProjectManagerColor tagErrorFill = 0;
    ProjectManagerColor tagErrorBorder = 0;
    ProjectManagerColor tagErrorText = 0;
    ProjectManagerColor checkboxOnFill = 0;
    ProjectManagerColor toggleOnFill = 0;
    ProjectManagerColor toggleOffFill = 0;
};

[[nodiscard]] auto ResolveProjectManagerSurfaceColors(const ui_theme::UiThemeRuntimeStore& theme)
    -> Result<ProjectManagerSurfaceColors>;
[[nodiscard]] auto ResolveProjectManagerSurfaceColors(const dgui::DguiContext& context)
    -> Result<ProjectManagerSurfaceColors>;

} // namespace duct::editor
