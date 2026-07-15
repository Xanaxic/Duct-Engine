#include "engine/ui/editor_surfaces/project_manager_surface_runtime.h"

namespace duct::editor {

auto ResolveProjectManagerSurfaceFonts(const ui_theme::UiThemeRuntimeStore& theme)
    -> Result<ProjectManagerSurfaceFonts> {
    auto heading = ui_theme::TryFont(theme, ui_theme::UiFontRole::Heading);
    auto ui = ui_theme::TryFont(theme, ui_theme::UiFontRole::Ui);
    auto small = ui_theme::TryFont(theme, ui_theme::UiFontRole::Small);
    auto mono = ui_theme::TryFont(theme, ui_theme::UiFontRole::Mono);
    if (heading.IsErr()) {
        return duct::PropagateError(std::move(heading).TakeError(),
                                    "ProjectManager surface theme heading font");
    }
    if (ui.IsErr()) {
        return duct::PropagateError(std::move(ui).TakeError(),
                                    "ProjectManager surface theme UI font");
    }
    if (small.IsErr()) {
        return duct::PropagateError(std::move(small).TakeError(),
                                    "ProjectManager surface theme small font");
    }
    if (mono.IsErr()) {
        return duct::PropagateError(std::move(mono).TakeError(),
                                    "ProjectManager surface theme mono font");
    }
    return Result<ProjectManagerSurfaceFonts>::Ok(ProjectManagerSurfaceFonts{
        .heading = heading.Unwrap(),
        .ui = ui.Unwrap(),
        .small = small.Unwrap(),
        .mono = mono.Unwrap(),
    });
}

} // namespace duct::editor
