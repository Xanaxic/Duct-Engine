#include "engine/ui/editor_surfaces/project_manager_visual_preview_runtime.h"

#include "engine/core/error/error_code.h"

#include <string>

namespace duct::editor {

auto ResolveProjectManagerVisualPreviewFonts(ui_theme::IUiFontResolver& resolver, float dpiScale)
    -> Result<ProjectManagerVisualPreviewFonts> {
    if (dpiScale <= 0.0F) {
        return Result<ProjectManagerVisualPreviewFonts>::Err(
            ErrorCode::InvalidData, "ProjectManager visual preview dpi scale must be positive",
            duct::ErrorSubsystem::Editor);
    }

    auto heading = resolver.ResolveFont(
        ui_theme::UiFontSpec{.family = "Inter", .style = "Medium", .sizePx = 24.0F * dpiScale});
    auto ui = resolver.ResolveFont(
        ui_theme::UiFontSpec{.family = "Inter", .style = "Regular", .sizePx = 19.0F * dpiScale});
    auto small = resolver.ResolveFont(
        ui_theme::UiFontSpec{.family = "Inter", .style = "Regular", .sizePx = 14.0F * dpiScale});
    if (heading.IsErr()) {
        return duct::PropagateError(std::move(heading).TakeError(),
                                    "ProjectManager visual preview heading font");
    }
    if (ui.IsErr()) {
        return duct::PropagateError(std::move(ui).TakeError(),
                                    "ProjectManager visual preview UI font");
    }
    if (small.IsErr()) {
        return duct::PropagateError(std::move(small).TakeError(),
                                    "ProjectManager visual preview small font");
    }
    return Result<ProjectManagerVisualPreviewFonts>::Ok(ProjectManagerVisualPreviewFonts{
        .heading = heading.Unwrap(), .ui = ui.Unwrap(), .small = small.Unwrap()});
}

} // namespace duct::editor
