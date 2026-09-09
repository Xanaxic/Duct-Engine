#include "engine/ui/editor_surfaces/project_manager_surface_runtime.h"

#include "engine/core/error/result_macros.h"

namespace duct::editor {

auto ResolveProjectManagerSurfaceFonts(const ui_theme::RuntimeStore& theme)
    -> Result<ProjectManagerSurfaceFonts> {
    auto heading = ui_theme::TryFont(theme, ui_theme::FontRole::Heading);
    auto ui = ui_theme::TryFont(theme, ui_theme::FontRole::Ui);
    auto small = ui_theme::TryFont(theme, ui_theme::FontRole::Small);
    auto mono = ui_theme::TryFont(theme, ui_theme::FontRole::Mono);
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

auto ResolveProjectManagerSurfaceFonts(const dgui::Context& context)
    -> Result<ProjectManagerSurfaceFonts> {
    DUCT_TRY_ASSIGN(auto heading, context.ResolveFont(ui_theme::FontRole::Heading));
    DUCT_TRY_ASSIGN(auto ui, context.ResolveFont(ui_theme::FontRole::Ui));
    DUCT_TRY_ASSIGN(auto small, context.ResolveFont(ui_theme::FontRole::Small));
    DUCT_TRY_ASSIGN(auto mono, context.ResolveFont(ui_theme::FontRole::Mono));
    return Result<ProjectManagerSurfaceFonts>::Ok(ProjectManagerSurfaceFonts{
        .heading = heading,
        .ui = ui,
        .small = small,
        .mono = mono,
    });
}

} // namespace duct::editor
