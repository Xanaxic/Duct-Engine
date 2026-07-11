#include "engine/ui/editor_surfaces/project_manager_visual_preview_runtime.h"

#include "engine/core/error/error_code.h"

#include <string>

namespace duct::editor {

auto ResolveProjectManagerVisualPreviewFonts(ui_theme::IUiFontResolver& resolver, float dpiScale)
    -> Result<ProjectManagerVisualPreviewFonts> {
    if (dpiScale <= 0.0F) {
        return Result<ProjectManagerVisualPreviewFonts>::Err(
            ErrorCode::InvalidData, "ProjectManager visual preview dpi scale must be positive");
    }

    auto heading = resolver.ResolveFont(
        ui_theme::UiFontSpec{.family = "Inter", .style = "Medium", .sizePx = 24.0F * dpiScale});
    auto ui = resolver.ResolveFont(
        ui_theme::UiFontSpec{.family = "Inter", .style = "Regular", .sizePx = 19.0F * dpiScale});
    auto small = resolver.ResolveFont(
        ui_theme::UiFontSpec{.family = "Inter", .style = "Regular", .sizePx = 14.0F * dpiScale});
    if (heading.IsErr()) {
        return Result<ProjectManagerVisualPreviewFonts>::Err(
            heading.GetError(),
            "ProjectManager visual preview heading font: " + std::string(heading.GetMessage()));
    }
    if (ui.IsErr()) {
        return Result<ProjectManagerVisualPreviewFonts>::Err(
            ui.GetError(),
            "ProjectManager visual preview UI font: " + std::string(ui.GetMessage()));
    }
    if (small.IsErr()) {
        return Result<ProjectManagerVisualPreviewFonts>::Err(
            small.GetError(),
            "ProjectManager visual preview small font: " + std::string(small.GetMessage()));
    }
    return Result<ProjectManagerVisualPreviewFonts>::Ok(ProjectManagerVisualPreviewFonts{
        .heading = heading.Unwrap(), .ui = ui.Unwrap(), .small = small.Unwrap()});
}

} // namespace duct::editor
