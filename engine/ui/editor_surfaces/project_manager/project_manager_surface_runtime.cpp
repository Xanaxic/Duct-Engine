#include "engine/ui/editor_surfaces/project_manager_surface_runtime.h"

#include "engine/core/error/result_macros.h"

namespace duct::editor::project_manager {

auto ResolveSurfaceFonts(const ui_theme::RuntimeStore& theme) -> Result<SurfaceFonts> {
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
    return Result<SurfaceFonts>::Ok(SurfaceFonts{
        .heading = heading.Unwrap(),
        .ui = ui.Unwrap(),
        .small = small.Unwrap(),
        .mono = mono.Unwrap(),
    });
}

auto ResolveSurfaceFonts(const dgui::Context& context) -> Result<SurfaceFonts> {
    DUCT_TRY_ASSIGN(auto heading, context.ResolveFont(ui_theme::FontRole::Heading));
    DUCT_TRY_ASSIGN(auto ui, context.ResolveFont(ui_theme::FontRole::Ui));
    DUCT_TRY_ASSIGN(auto small, context.ResolveFont(ui_theme::FontRole::Small));
    DUCT_TRY_ASSIGN(auto mono, context.ResolveFont(ui_theme::FontRole::Mono));
    return Result<SurfaceFonts>::Ok(SurfaceFonts{
        .heading = heading,
        .ui = ui,
        .small = small,
        .mono = mono,
    });
}

} // namespace duct::editor::project_manager
