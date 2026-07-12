#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <cstdint>

namespace duct::editor {

using ProjectManagerVisualColor = std::uint32_t;

struct ProjectManagerVisualPreviewColors {
    ProjectManagerVisualColor chrome = 0;
    ProjectManagerVisualColor canvas = 0;
    ProjectManagerVisualColor navigation = 0;
    ProjectManagerVisualColor toolbar = 0;
    ProjectManagerVisualColor panel = 0;
    ProjectManagerVisualColor inset = 0;
    ProjectManagerVisualColor card = 0;
    ProjectManagerVisualColor cardHover = 0;
    ProjectManagerVisualColor control = 0;
    ProjectManagerVisualColor controlHover = 0;
    ProjectManagerVisualColor border = 0;
    ProjectManagerVisualColor borderStrong = 0;
    ProjectManagerVisualColor text = 0;
    ProjectManagerVisualColor secondary = 0;
    ProjectManagerVisualColor muted = 0;
    ProjectManagerVisualColor textOnAccent = 0;
    ProjectManagerVisualColor accent = 0;
    ProjectManagerVisualColor accentHover = 0;
    ProjectManagerVisualColor error = 0;
    ProjectManagerVisualColor danger = 0;
    ProjectManagerVisualColor dangerHover = 0;
    ProjectManagerVisualColor surfaceActive = 0;
    ProjectManagerVisualColor surfaceSelected = 0;
    ProjectManagerVisualColor popup = 0;
    ProjectManagerVisualColor popupBorder = 0;
    ProjectManagerVisualColor search = 0;
    ProjectManagerVisualColor pathField = 0;
    ProjectManagerVisualColor metadata = 0;
    ProjectManagerVisualColor thumbnail = 0;
    ProjectManagerVisualColor modal = 0;
    ProjectManagerVisualColor modalHeader = 0;
    ProjectManagerVisualColor modalFooter = 0;
    ProjectManagerVisualColor modalSidebar = 0;
    ProjectManagerVisualColor modalSidebarInset = 0;
    ProjectManagerVisualColor modalAccent = 0;
    ProjectManagerVisualColor modalAccentHover = 0;
    ProjectManagerVisualColor statusBar = 0;
    ProjectManagerVisualColor navigationShadow = 0;
    ProjectManagerVisualColor divider = 0;
    ProjectManagerVisualColor transparentOverlay = 0;
    ProjectManagerVisualColor dimOverlay = 0;
    ProjectManagerVisualColor tabInactive = 0;
    ProjectManagerVisualColor settingsButton = 0;
    ProjectManagerVisualColor scrollbarTrack = 0;
    ProjectManagerVisualColor scrollbarGrab = 0;
    ProjectManagerVisualColor tagNeutralFill = 0;
    ProjectManagerVisualColor tagNeutralBorder = 0;
    ProjectManagerVisualColor tagNeutralText = 0;
    ProjectManagerVisualColor tagInfoFill = 0;
    ProjectManagerVisualColor tagInfoBorder = 0;
    ProjectManagerVisualColor tagInfoText = 0;
    ProjectManagerVisualColor tagSuccessFill = 0;
    ProjectManagerVisualColor tagSuccessBorder = 0;
    ProjectManagerVisualColor tagSuccessText = 0;
    ProjectManagerVisualColor tagWarningFill = 0;
    ProjectManagerVisualColor tagWarningBorder = 0;
    ProjectManagerVisualColor tagWarningText = 0;
    ProjectManagerVisualColor tagErrorFill = 0;
    ProjectManagerVisualColor tagErrorBorder = 0;
    ProjectManagerVisualColor tagErrorText = 0;
    ProjectManagerVisualColor checkboxOnFill = 0;
    ProjectManagerVisualColor toggleOnFill = 0;
    ProjectManagerVisualColor toggleOffFill = 0;
};

[[nodiscard]] auto ResolveProjectManagerVisualPreviewColors(
    const ui_theme::UiThemeRuntimeStore& theme) -> Result<ProjectManagerVisualPreviewColors>;

} // namespace duct::editor
