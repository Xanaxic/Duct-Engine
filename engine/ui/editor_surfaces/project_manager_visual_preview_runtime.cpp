#include "engine/ui/editor_surfaces/project_manager_visual_preview_runtime.h"

namespace duct::editor {

auto ResolveProjectManagerVisualPreviewFonts(const ui_theme::UiThemeRuntimeStore& theme)
    -> Result<ProjectManagerVisualPreviewFonts> {
    auto heading = ui_theme::TryFont(theme, ui_theme::UiFontRole::Heading);
    auto ui = ui_theme::TryFont(theme, ui_theme::UiFontRole::Ui);
    auto small = ui_theme::TryFont(theme, ui_theme::UiFontRole::Small);
    auto mono = ui_theme::TryFont(theme, ui_theme::UiFontRole::Mono);
    if (heading.IsErr()) {
        return duct::PropagateError(std::move(heading).TakeError(),
                                    "ProjectManager visual preview theme heading font");
    }
    if (ui.IsErr()) {
        return duct::PropagateError(std::move(ui).TakeError(),
                                    "ProjectManager visual preview theme UI font");
    }
    if (small.IsErr()) {
        return duct::PropagateError(std::move(small).TakeError(),
                                    "ProjectManager visual preview theme small font");
    }
    if (mono.IsErr()) {
        return duct::PropagateError(std::move(mono).TakeError(),
                                    "ProjectManager visual preview theme mono font");
    }
    return Result<ProjectManagerVisualPreviewFonts>::Ok(ProjectManagerVisualPreviewFonts{
        .heading = heading.Unwrap(),
        .ui = ui.Unwrap(),
        .small = small.Unwrap(),
        .mono = mono.Unwrap(),
    });
}

} // namespace duct::editor
