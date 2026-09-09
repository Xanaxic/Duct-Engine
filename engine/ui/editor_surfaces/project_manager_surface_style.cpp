#include "engine/ui/editor_surfaces/project_manager_surface_style.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_controls.h"

#include <array>
#include <string>

namespace duct::editor {

namespace {

[[nodiscard]] auto AssignColor(ProjectManagerColor& target,
                               const ui_theme::RuntimeStore& theme,
                               ui_theme::ColorRole role) -> Result<void> {
    auto color = ui_theme::TryColor(theme, role);
    if (color.IsErr()) {
        return Result<void>::Err(std::move(color).TakeError());
    }
    target = dgui::PackColor(color.Unwrap());
    return Result<void>::Ok();
}

} // namespace

auto ResolveProjectManagerSurfaceColors(const ui_theme::RuntimeStore& theme)
    -> Result<ProjectManagerSurfaceColors> {
    if (theme.Current() == nullptr) {
        return Result<ProjectManagerSurfaceColors>::Err(
            ErrorCode::InvalidData, "ProjectManager surface requires theme tokens",
            duct::ErrorSubsystem::Editor);
    }

    ProjectManagerSurfaceColors colors{};
    auto assign = [&](ProjectManagerColor& target, ui_theme::ColorRole role) -> Result<void> {
        return AssignColor(target, theme, role);
    };

    std::array colorResults = {
        assign(colors.chrome, ui_theme::ColorRole::SurfaceChrome),
        // The content workspace continues the toolbar's neutral backdrop. Card/detail panels stay
        // on SurfacePanel and therefore remain visually distinct from the surrounding workspace.
        assign(colors.canvas, ui_theme::ColorRole::SurfaceToolbar),
        assign(colors.navigation, ui_theme::ColorRole::SurfacePanel),
        assign(colors.toolbar, ui_theme::ColorRole::SurfaceToolbar),
        assign(colors.panel, ui_theme::ColorRole::SurfacePanel),
        assign(colors.inset, ui_theme::ColorRole::SurfaceInset),
        assign(colors.cardHover, ui_theme::ColorRole::SurfaceRaisedHover),
        // Project Manager's registered visual family uses a raised neutral rest surface for form
        // controls, Secondary actions, and disabled Primary actions. SurfaceControl currently
        // matches the modal/panel background and would erase that state distinction.
        assign(colors.control, ui_theme::ColorRole::SurfaceRaised),
        assign(colors.controlHover, ui_theme::ColorRole::SurfaceControlHover),
        assign(colors.border, ui_theme::ColorRole::Border),
        assign(colors.borderStrong, ui_theme::ColorRole::BorderStrong),
        assign(colors.text, ui_theme::ColorRole::TextPrimary),
        assign(colors.secondary, ui_theme::ColorRole::TextSecondary),
        assign(colors.muted, ui_theme::ColorRole::TextDisabled),
        assign(colors.textOnAccent, ui_theme::ColorRole::TextOnAccent),
        assign(colors.accent, ui_theme::ColorRole::Accent),
        assign(colors.accentHover, ui_theme::ColorRole::AccentHovered),
        assign(colors.error, ui_theme::ColorRole::Error),
        assign(colors.danger, ui_theme::ColorRole::Danger),
        assign(colors.dangerHover, ui_theme::ColorRole::DangerHovered),
        assign(colors.surfaceActive, ui_theme::ColorRole::SurfaceActive),
        assign(colors.surfaceSelected, ui_theme::ColorRole::SurfaceSelected),
        assign(colors.popup, ui_theme::ColorRole::SurfacePopup),
        assign(colors.popupBorder, ui_theme::ColorRole::SurfacePopupBorder),
        assign(colors.search, ui_theme::ColorRole::SurfaceSearch),
        assign(colors.pathField, ui_theme::ColorRole::SurfacePathField),
        assign(colors.metadata, ui_theme::ColorRole::SurfaceMetadata),
        assign(colors.thumbnail, ui_theme::ColorRole::SurfaceThumbnail),
        assign(colors.modal, ui_theme::ColorRole::SurfaceModal),
        assign(colors.modalSidebar, ui_theme::ColorRole::SurfaceModalSidebar),
        assign(colors.modalSidebarInset, ui_theme::ColorRole::SurfaceModalSidebarInset),
        assign(colors.modalAccent, ui_theme::ColorRole::SurfaceModalAccent),
        assign(colors.modalAccentHover, ui_theme::ColorRole::SurfaceModalAccentHovered),
        assign(colors.statusBar, ui_theme::ColorRole::SurfaceStatusBar),
        assign(colors.navigationShadow, ui_theme::ColorRole::NavigationShadow),
        assign(colors.divider, ui_theme::ColorRole::Divider),
        assign(colors.transparentOverlay, ui_theme::ColorRole::OverlayTransparent),
        assign(colors.dimOverlay, ui_theme::ColorRole::OverlayDim),
        assign(colors.tabInactive, ui_theme::ColorRole::TabInactive),
        assign(colors.settingsButton, ui_theme::ColorRole::SettingsButton),
        assign(colors.scrollbarTrack, ui_theme::ColorRole::ScrollbarTrack),
        assign(colors.scrollbarGrab, ui_theme::ColorRole::ScrollbarGrab),
        assign(colors.tagNeutralFill, ui_theme::ColorRole::TagNeutralFill),
        assign(colors.tagNeutralBorder, ui_theme::ColorRole::TagNeutralBorder),
        assign(colors.tagNeutralText, ui_theme::ColorRole::TagNeutralText),
        assign(colors.tagInfoFill, ui_theme::ColorRole::TagInfoFill),
        assign(colors.tagInfoBorder, ui_theme::ColorRole::TagInfoBorder),
        assign(colors.tagInfoText, ui_theme::ColorRole::TagInfoText),
        assign(colors.tagSuccessFill, ui_theme::ColorRole::TagSuccessFill),
        assign(colors.tagSuccessBorder, ui_theme::ColorRole::TagSuccessBorder),
        assign(colors.tagSuccessText, ui_theme::ColorRole::TagSuccessText),
        assign(colors.tagWarningFill, ui_theme::ColorRole::TagWarningFill),
        assign(colors.tagWarningBorder, ui_theme::ColorRole::TagWarningBorder),
        assign(colors.tagWarningText, ui_theme::ColorRole::TagWarningText),
        assign(colors.tagErrorFill, ui_theme::ColorRole::TagErrorFill),
        assign(colors.tagErrorBorder, ui_theme::ColorRole::TagErrorBorder),
        assign(colors.tagErrorText, ui_theme::ColorRole::TagErrorText),
        assign(colors.toggleOnFill, ui_theme::ColorRole::ToggleOnFill),
        assign(colors.toggleOffFill, ui_theme::ColorRole::ToggleOffFill),
    };
    for (auto& result : colorResults) {
        if (result.IsErr()) {
            return Result<ProjectManagerSurfaceColors>::Err(std::move(result).TakeError());
        }
    }

    return Result<ProjectManagerSurfaceColors>::Ok(colors);
}

auto ResolveProjectManagerSurfaceColors(const dgui::Context& context)
    -> Result<ProjectManagerSurfaceColors> {
    if (!context.IsActive()) {
        return Result<ProjectManagerSurfaceColors>::Err(
            ErrorCode::InvalidState, "ProjectManager surface requires an active DGUI context",
            duct::ErrorSubsystem::Editor);
    }
    ProjectManagerSurfaceColors colors{};
    auto assign = [&](ProjectManagerColor& target, ui_theme::ColorRole role) -> Result<void> {
        auto color = context.ResolveColor(role);
        if (color.IsErr()) {
            return Result<void>::Err(std::move(color).TakeError());
        }
        target = color.Unwrap();
        return Result<void>::Ok();
    };
    std::array colorResults = {
        assign(colors.chrome, ui_theme::ColorRole::SurfaceChrome),
        assign(colors.canvas, ui_theme::ColorRole::SurfaceToolbar),
        assign(colors.navigation, ui_theme::ColorRole::SurfacePanel),
        assign(colors.toolbar, ui_theme::ColorRole::SurfaceToolbar),
        assign(colors.panel, ui_theme::ColorRole::SurfacePanel),
        assign(colors.inset, ui_theme::ColorRole::SurfaceInset),
        assign(colors.cardHover, ui_theme::ColorRole::SurfaceRaisedHover),
        assign(colors.control, ui_theme::ColorRole::SurfaceRaised),
        assign(colors.controlHover, ui_theme::ColorRole::SurfaceControlHover),
        assign(colors.border, ui_theme::ColorRole::Border),
        assign(colors.borderStrong, ui_theme::ColorRole::BorderStrong),
        assign(colors.text, ui_theme::ColorRole::TextPrimary),
        assign(colors.secondary, ui_theme::ColorRole::TextSecondary),
        assign(colors.muted, ui_theme::ColorRole::TextDisabled),
        assign(colors.textOnAccent, ui_theme::ColorRole::TextOnAccent),
        assign(colors.accent, ui_theme::ColorRole::Accent),
        assign(colors.accentHover, ui_theme::ColorRole::AccentHovered),
        assign(colors.error, ui_theme::ColorRole::Error),
        assign(colors.danger, ui_theme::ColorRole::Danger),
        assign(colors.dangerHover, ui_theme::ColorRole::DangerHovered),
        assign(colors.surfaceActive, ui_theme::ColorRole::SurfaceActive),
        assign(colors.surfaceSelected, ui_theme::ColorRole::SurfaceSelected),
        assign(colors.popup, ui_theme::ColorRole::SurfacePopup),
        assign(colors.popupBorder, ui_theme::ColorRole::SurfacePopupBorder),
        assign(colors.search, ui_theme::ColorRole::SurfaceSearch),
        assign(colors.pathField, ui_theme::ColorRole::SurfacePathField),
        assign(colors.metadata, ui_theme::ColorRole::SurfaceMetadata),
        assign(colors.thumbnail, ui_theme::ColorRole::SurfaceThumbnail),
        assign(colors.modal, ui_theme::ColorRole::SurfaceModal),
        assign(colors.modalSidebar, ui_theme::ColorRole::SurfaceModalSidebar),
        assign(colors.modalSidebarInset, ui_theme::ColorRole::SurfaceModalSidebarInset),
        assign(colors.modalAccent, ui_theme::ColorRole::SurfaceModalAccent),
        assign(colors.modalAccentHover, ui_theme::ColorRole::SurfaceModalAccentHovered),
        assign(colors.statusBar, ui_theme::ColorRole::SurfaceStatusBar),
        assign(colors.navigationShadow, ui_theme::ColorRole::NavigationShadow),
        assign(colors.divider, ui_theme::ColorRole::Divider),
        assign(colors.transparentOverlay, ui_theme::ColorRole::OverlayTransparent),
        assign(colors.dimOverlay, ui_theme::ColorRole::OverlayDim),
        assign(colors.tabInactive, ui_theme::ColorRole::TabInactive),
        assign(colors.settingsButton, ui_theme::ColorRole::SettingsButton),
        assign(colors.scrollbarTrack, ui_theme::ColorRole::ScrollbarTrack),
        assign(colors.scrollbarGrab, ui_theme::ColorRole::ScrollbarGrab),
        assign(colors.tagNeutralFill, ui_theme::ColorRole::TagNeutralFill),
        assign(colors.tagNeutralBorder, ui_theme::ColorRole::TagNeutralBorder),
        assign(colors.tagNeutralText, ui_theme::ColorRole::TagNeutralText),
        assign(colors.tagInfoFill, ui_theme::ColorRole::TagInfoFill),
        assign(colors.tagInfoBorder, ui_theme::ColorRole::TagInfoBorder),
        assign(colors.tagInfoText, ui_theme::ColorRole::TagInfoText),
        assign(colors.tagSuccessFill, ui_theme::ColorRole::TagSuccessFill),
        assign(colors.tagSuccessBorder, ui_theme::ColorRole::TagSuccessBorder),
        assign(colors.tagSuccessText, ui_theme::ColorRole::TagSuccessText),
        assign(colors.tagWarningFill, ui_theme::ColorRole::TagWarningFill),
        assign(colors.tagWarningBorder, ui_theme::ColorRole::TagWarningBorder),
        assign(colors.tagWarningText, ui_theme::ColorRole::TagWarningText),
        assign(colors.tagErrorFill, ui_theme::ColorRole::TagErrorFill),
        assign(colors.tagErrorBorder, ui_theme::ColorRole::TagErrorBorder),
        assign(colors.tagErrorText, ui_theme::ColorRole::TagErrorText),
        assign(colors.toggleOnFill, ui_theme::ColorRole::ToggleOnFill),
        assign(colors.toggleOffFill, ui_theme::ColorRole::ToggleOffFill),
    };
    for (auto& result : colorResults) {
        if (result.IsErr()) {
            return Result<ProjectManagerSurfaceColors>::Err(std::move(result).TakeError());
        }
    }
    return Result<ProjectManagerSurfaceColors>::Ok(colors);
}

} // namespace duct::editor
