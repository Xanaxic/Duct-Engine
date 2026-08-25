#include "engine/ui/editor_surfaces/project_manager_surface_style.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_controls.h"

#include <array>
#include <string>

namespace duct::editor {

namespace {

[[nodiscard]] auto AssignColor(ProjectManagerColor& target,
                               const ui_theme::UiThemeRuntimeStore& theme,
                               ui_theme::UiColorRole role) -> Result<void> {
    auto color = ui_theme::TryColor(theme, role);
    if (color.IsErr()) {
        return Result<void>::Err(std::move(color).TakeError());
    }
    target = dgui::PackColor(color.Unwrap());
    return Result<void>::Ok();
}

} // namespace

auto ResolveProjectManagerSurfaceColors(const ui_theme::UiThemeRuntimeStore& theme)
    -> Result<ProjectManagerSurfaceColors> {
    if (theme.Current() == nullptr) {
        return Result<ProjectManagerSurfaceColors>::Err(
            ErrorCode::InvalidData, "ProjectManager surface requires theme tokens",
            duct::ErrorSubsystem::Editor);
    }

    ProjectManagerSurfaceColors colors{};
    auto assign = [&](ProjectManagerColor& target, ui_theme::UiColorRole role) -> Result<void> {
        return AssignColor(target, theme, role);
    };

    std::array<Result<void>, 60> colorResults = {
        assign(colors.chrome, ui_theme::UiColorRole::SurfaceChrome),
        // The content workspace continues the toolbar's neutral backdrop. Card/detail panels stay
        // on SurfacePanel and therefore remain visually distinct from the surrounding workspace.
        assign(colors.canvas, ui_theme::UiColorRole::SurfaceToolbar),
        assign(colors.navigation, ui_theme::UiColorRole::SurfacePanel),
        assign(colors.toolbar, ui_theme::UiColorRole::SurfaceToolbar),
        assign(colors.panel, ui_theme::UiColorRole::SurfacePanel),
        assign(colors.inset, ui_theme::UiColorRole::SurfaceInset),
        assign(colors.cardHover, ui_theme::UiColorRole::SurfaceRaisedHover),
        // Project Manager's registered visual family uses a raised neutral rest surface for form
        // controls, Secondary actions, and disabled Primary actions. SurfaceControl currently
        // matches the modal/panel background and would erase that state distinction.
        assign(colors.control, ui_theme::UiColorRole::SurfaceRaised),
        assign(colors.controlHover, ui_theme::UiColorRole::SurfaceControlHover),
        assign(colors.border, ui_theme::UiColorRole::Border),
        assign(colors.borderStrong, ui_theme::UiColorRole::BorderStrong),
        assign(colors.text, ui_theme::UiColorRole::TextPrimary),
        assign(colors.secondary, ui_theme::UiColorRole::TextSecondary),
        assign(colors.muted, ui_theme::UiColorRole::TextDisabled),
        assign(colors.textOnAccent, ui_theme::UiColorRole::TextOnAccent),
        assign(colors.accent, ui_theme::UiColorRole::Accent),
        assign(colors.accentHover, ui_theme::UiColorRole::AccentHovered),
        assign(colors.error, ui_theme::UiColorRole::Error),
        assign(colors.danger, ui_theme::UiColorRole::Danger),
        assign(colors.dangerHover, ui_theme::UiColorRole::DangerHovered),
        assign(colors.surfaceActive, ui_theme::UiColorRole::SurfaceActive),
        assign(colors.surfaceSelected, ui_theme::UiColorRole::SurfaceSelected),
        assign(colors.popup, ui_theme::UiColorRole::SurfacePopup),
        assign(colors.popupBorder, ui_theme::UiColorRole::SurfacePopupBorder),
        assign(colors.search, ui_theme::UiColorRole::SurfaceSearch),
        assign(colors.pathField, ui_theme::UiColorRole::SurfacePathField),
        assign(colors.metadata, ui_theme::UiColorRole::SurfaceMetadata),
        assign(colors.thumbnail, ui_theme::UiColorRole::SurfaceThumbnail),
        assign(colors.modal, ui_theme::UiColorRole::SurfaceModal),
        assign(colors.modalSidebar, ui_theme::UiColorRole::SurfaceModalSidebar),
        assign(colors.modalSidebarInset, ui_theme::UiColorRole::SurfaceModalSidebarInset),
        assign(colors.modalAccent, ui_theme::UiColorRole::SurfaceModalAccent),
        assign(colors.modalAccentHover, ui_theme::UiColorRole::SurfaceModalAccentHovered),
        assign(colors.statusBar, ui_theme::UiColorRole::SurfaceStatusBar),
        assign(colors.navigationShadow, ui_theme::UiColorRole::NavigationShadow),
        assign(colors.divider, ui_theme::UiColorRole::Divider),
        assign(colors.transparentOverlay, ui_theme::UiColorRole::OverlayTransparent),
        assign(colors.dimOverlay, ui_theme::UiColorRole::OverlayDim),
        assign(colors.tabInactive, ui_theme::UiColorRole::TabInactive),
        assign(colors.settingsButton, ui_theme::UiColorRole::SettingsButton),
        assign(colors.scrollbarTrack, ui_theme::UiColorRole::ScrollbarTrack),
        assign(colors.scrollbarGrab, ui_theme::UiColorRole::ScrollbarGrab),
        assign(colors.tagNeutralFill, ui_theme::UiColorRole::TagNeutralFill),
        assign(colors.tagNeutralBorder, ui_theme::UiColorRole::TagNeutralBorder),
        assign(colors.tagNeutralText, ui_theme::UiColorRole::TagNeutralText),
        assign(colors.tagInfoFill, ui_theme::UiColorRole::TagInfoFill),
        assign(colors.tagInfoBorder, ui_theme::UiColorRole::TagInfoBorder),
        assign(colors.tagInfoText, ui_theme::UiColorRole::TagInfoText),
        assign(colors.tagSuccessFill, ui_theme::UiColorRole::TagSuccessFill),
        assign(colors.tagSuccessBorder, ui_theme::UiColorRole::TagSuccessBorder),
        assign(colors.tagSuccessText, ui_theme::UiColorRole::TagSuccessText),
        assign(colors.tagWarningFill, ui_theme::UiColorRole::TagWarningFill),
        assign(colors.tagWarningBorder, ui_theme::UiColorRole::TagWarningBorder),
        assign(colors.tagWarningText, ui_theme::UiColorRole::TagWarningText),
        assign(colors.tagErrorFill, ui_theme::UiColorRole::TagErrorFill),
        assign(colors.tagErrorBorder, ui_theme::UiColorRole::TagErrorBorder),
        assign(colors.tagErrorText, ui_theme::UiColorRole::TagErrorText),
        assign(colors.checkboxOnFill, ui_theme::UiColorRole::CheckboxOnFill),
        assign(colors.toggleOnFill, ui_theme::UiColorRole::ToggleOnFill),
        assign(colors.toggleOffFill, ui_theme::UiColorRole::ToggleOffFill),
    };
    for (auto& result : colorResults) {
        if (result.IsErr()) {
            return Result<ProjectManagerSurfaceColors>::Err(std::move(result).TakeError());
        }
    }

    return Result<ProjectManagerSurfaceColors>::Ok(colors);
}

auto ResolveProjectManagerSurfaceColors(const dgui::DguiContext& context)
    -> Result<ProjectManagerSurfaceColors> {
    if (!context.IsActive()) {
        return Result<ProjectManagerSurfaceColors>::Err(
            ErrorCode::InvalidState, "ProjectManager surface requires an active DGUI context",
            duct::ErrorSubsystem::Editor);
    }
    ProjectManagerSurfaceColors colors{};
    auto assign = [&](ProjectManagerColor& target, ui_theme::UiColorRole role) -> Result<void> {
        auto color = context.ResolveColor(role);
        if (color.IsErr()) {
            return Result<void>::Err(std::move(color).TakeError());
        }
        target = color.Unwrap();
        return Result<void>::Ok();
    };
    std::array<Result<void>, 60> colorResults = {
        assign(colors.chrome, ui_theme::UiColorRole::SurfaceChrome),
        assign(colors.canvas, ui_theme::UiColorRole::SurfaceToolbar),
        assign(colors.navigation, ui_theme::UiColorRole::SurfacePanel),
        assign(colors.toolbar, ui_theme::UiColorRole::SurfaceToolbar),
        assign(colors.panel, ui_theme::UiColorRole::SurfacePanel),
        assign(colors.inset, ui_theme::UiColorRole::SurfaceInset),
        assign(colors.cardHover, ui_theme::UiColorRole::SurfaceRaisedHover),
        assign(colors.control, ui_theme::UiColorRole::SurfaceRaised),
        assign(colors.controlHover, ui_theme::UiColorRole::SurfaceControlHover),
        assign(colors.border, ui_theme::UiColorRole::Border),
        assign(colors.borderStrong, ui_theme::UiColorRole::BorderStrong),
        assign(colors.text, ui_theme::UiColorRole::TextPrimary),
        assign(colors.secondary, ui_theme::UiColorRole::TextSecondary),
        assign(colors.muted, ui_theme::UiColorRole::TextDisabled),
        assign(colors.textOnAccent, ui_theme::UiColorRole::TextOnAccent),
        assign(colors.accent, ui_theme::UiColorRole::Accent),
        assign(colors.accentHover, ui_theme::UiColorRole::AccentHovered),
        assign(colors.error, ui_theme::UiColorRole::Error),
        assign(colors.danger, ui_theme::UiColorRole::Danger),
        assign(colors.dangerHover, ui_theme::UiColorRole::DangerHovered),
        assign(colors.surfaceActive, ui_theme::UiColorRole::SurfaceActive),
        assign(colors.surfaceSelected, ui_theme::UiColorRole::SurfaceSelected),
        assign(colors.popup, ui_theme::UiColorRole::SurfacePopup),
        assign(colors.popupBorder, ui_theme::UiColorRole::SurfacePopupBorder),
        assign(colors.search, ui_theme::UiColorRole::SurfaceSearch),
        assign(colors.pathField, ui_theme::UiColorRole::SurfacePathField),
        assign(colors.metadata, ui_theme::UiColorRole::SurfaceMetadata),
        assign(colors.thumbnail, ui_theme::UiColorRole::SurfaceThumbnail),
        assign(colors.modal, ui_theme::UiColorRole::SurfaceModal),
        assign(colors.modalSidebar, ui_theme::UiColorRole::SurfaceModalSidebar),
        assign(colors.modalSidebarInset, ui_theme::UiColorRole::SurfaceModalSidebarInset),
        assign(colors.modalAccent, ui_theme::UiColorRole::SurfaceModalAccent),
        assign(colors.modalAccentHover, ui_theme::UiColorRole::SurfaceModalAccentHovered),
        assign(colors.statusBar, ui_theme::UiColorRole::SurfaceStatusBar),
        assign(colors.navigationShadow, ui_theme::UiColorRole::NavigationShadow),
        assign(colors.divider, ui_theme::UiColorRole::Divider),
        assign(colors.transparentOverlay, ui_theme::UiColorRole::OverlayTransparent),
        assign(colors.dimOverlay, ui_theme::UiColorRole::OverlayDim),
        assign(colors.tabInactive, ui_theme::UiColorRole::TabInactive),
        assign(colors.settingsButton, ui_theme::UiColorRole::SettingsButton),
        assign(colors.scrollbarTrack, ui_theme::UiColorRole::ScrollbarTrack),
        assign(colors.scrollbarGrab, ui_theme::UiColorRole::ScrollbarGrab),
        assign(colors.tagNeutralFill, ui_theme::UiColorRole::TagNeutralFill),
        assign(colors.tagNeutralBorder, ui_theme::UiColorRole::TagNeutralBorder),
        assign(colors.tagNeutralText, ui_theme::UiColorRole::TagNeutralText),
        assign(colors.tagInfoFill, ui_theme::UiColorRole::TagInfoFill),
        assign(colors.tagInfoBorder, ui_theme::UiColorRole::TagInfoBorder),
        assign(colors.tagInfoText, ui_theme::UiColorRole::TagInfoText),
        assign(colors.tagSuccessFill, ui_theme::UiColorRole::TagSuccessFill),
        assign(colors.tagSuccessBorder, ui_theme::UiColorRole::TagSuccessBorder),
        assign(colors.tagSuccessText, ui_theme::UiColorRole::TagSuccessText),
        assign(colors.tagWarningFill, ui_theme::UiColorRole::TagWarningFill),
        assign(colors.tagWarningBorder, ui_theme::UiColorRole::TagWarningBorder),
        assign(colors.tagWarningText, ui_theme::UiColorRole::TagWarningText),
        assign(colors.tagErrorFill, ui_theme::UiColorRole::TagErrorFill),
        assign(colors.tagErrorBorder, ui_theme::UiColorRole::TagErrorBorder),
        assign(colors.tagErrorText, ui_theme::UiColorRole::TagErrorText),
        assign(colors.checkboxOnFill, ui_theme::UiColorRole::CheckboxOnFill),
        assign(colors.toggleOnFill, ui_theme::UiColorRole::ToggleOnFill),
        assign(colors.toggleOffFill, ui_theme::UiColorRole::ToggleOffFill),
    };
    for (auto& result : colorResults) {
        if (result.IsErr()) {
            return Result<ProjectManagerSurfaceColors>::Err(std::move(result).TakeError());
        }
    }
    return Result<ProjectManagerSurfaceColors>::Ok(colors);
}

} // namespace duct::editor
