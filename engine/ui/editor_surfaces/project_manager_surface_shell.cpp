#include "engine/ui/editor_surfaces/project_manager_surface_internal.h"

#include "engine/ui/editor_surfaces/project_manager_surface_actions_internal.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::editor::project_manager {

[[nodiscard]] auto ComposeNavigation(const DrawContext& context, const dgui::Vec2& origin,
                                     const SurfaceLayout& layout, SurfaceState& state)
    -> Result<void> {
    const dgui::Vec2 min = Min(origin, layout.navigation);
    const dgui::Vec2 max = Max(origin, layout.navigation);
    const NavigationTabDesc tabs[] = {
        {"pm_visual_projects", "Projects", Scaled(context, 150.0F), 0},
        {"pm_visual_templates", "Templates", Scaled(context, 146.0F), 1},
    };
    auto navigation = DrawNavigation(Controls(context), NavigationDesc{
                                                            .min = min,
                                                            .max = max,
                                                            .tabs = tabs,
                                                            .outerMargin = layout.outerMargin,
                                                            .activeTab = state.activeTab,
                                                        });
    if (navigation.IsErr()) {
        return Result<void>::Err(std::move(navigation).TakeError());
    }
    state.activeTab = navigation.Unwrap().activeTab;
    if (navigation.Unwrap().settingsClicked) {
        state.settingsOpen = true;
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ComposeProjectToolbar(const DrawContext& context, const dgui::Vec2& origin,
                                         const SurfaceLayout& layout, const ContentView& content,
                                         SurfaceState& state, SurfaceResult& surfaceResult)
    -> Result<void> {
    const dgui::Vec2 min = Min(origin, layout.toolbar);
    const dgui::Vec2 max = Max(origin, layout.toolbar);
    const ToolbarActionDesc actions[] = {
        {.stableId = "pm_visual_new",
         .label = "New Project",
         .iconRole = ui_theme::EditorIconRole::ProjectManagerNewProject,
         .width = Scaled(context, 164.0F),
         .semantics = {.role = editor_widgets::ActionRole::Utility},
         .iconTone = ButtonIconTone::Accent,
         .enabled = content.capabilities.newProject},
        {.stableId = "pm_visual_import",
         .label = "Import",
         .iconRole = ui_theme::EditorIconRole::ProjectManagerImport,
         .width = Scaled(context, 124.0F),
         .semantics = {.role = editor_widgets::ActionRole::Utility},
         .enabled = content.capabilities.importProject},
        {.stableId = "pm_visual_scan",
         .label = content.scanInProgress ? "Cancel Scan" : "Scan Folder",
         .iconRole = ui_theme::EditorIconRole::ProjectManagerScanFolder,
         .width = Scaled(context, 164.0F),
         .semantics = {.role = editor_widgets::ActionRole::Utility},
         .enabled = content.scanInProgress || content.capabilities.scanFolder},
    };
    auto toolbar =
        DrawProjectToolbar(Controls(context), ProjectToolbarDesc{
                                                  .min = min,
                                                  .max = max,
                                                  .actions = actions,
                                                  .responsiveClass = layout.responsiveClass,
                                                  .outerMargin = layout.outerMargin,
                                                  .searchBuffer = state.searchBuffer,
                                                  .searchBufferSize = sizeof(state.searchBuffer),
                                                  .sortPreset = state.sortPreset,
                                                  .sortItems = content.projectSortItems,
                                              });
    if (toolbar.IsErr()) {
        return Result<void>::Err(std::move(toolbar).TakeError());
    }
    state.sortPreset = toolbar.Unwrap().sortPreset;
    AppendToolbarIntents(toolbar.Unwrap(), content.scanInProgress, surfaceResult);
    if (toolbar.Unwrap().firstActionClicked) {
        OpenNewProjectModal(content, state, 0);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ComposeTemplateToolbar(const DrawContext& context, const dgui::Vec2& origin,
                                          const SurfaceLayout& layout, SurfaceState& state)
    -> Result<void> {
    const dgui::Vec2 min = Min(origin, layout.toolbar);
    const dgui::Vec2 max = Max(origin, layout.toolbar);
    auto toolbar = DrawTemplateToolbar(Controls(context),
                                       TemplateToolbarDesc{
                                           .min = min,
                                           .max = max,
                                           .responsiveClass = layout.responsiveClass,
                                           .searchBuffer = state.templateSearchBuffer,
                                           .searchBufferSize = sizeof(state.templateSearchBuffer),
                                           .filter = state.templateFilter,
                                       });
    if (toolbar.IsErr()) {
        return Result<void>::Err(std::move(toolbar).TakeError());
    }
    state.templateFilter = toolbar.Unwrap().filter;
    return Result<void>::Ok();
}

[[nodiscard]] auto ComposeStatusBar(const DrawContext& context, const dgui::Vec2& origin,
                                    const SurfaceLayout& layout, const SummaryView& summary,
                                    const CapabilityView& capabilities, const SurfaceState& state,
                                    SurfaceResult& surfaceResult) -> Result<void> {
    const dgui::Vec2 min = Min(origin, layout.statusBar);
    const dgui::Vec2 max = Max(origin, layout.statusBar);
    auto status =
        DrawStatusBar(Controls(context), StatusBarDesc{
                                             .min = min,
                                             .max = max,
                                             .responsiveClass = layout.responsiveClass,
                                             .outerMargin = layout.outerMargin,
                                             .activeTab = state.activeTab,
                                             .engineText = summary.statusEngineText,
                                             .projectCountText = summary.projectCountText,
                                             .lastScanText = summary.lastScanText,
                                             .updateActionLabel = summary.updateActionLabel,
                                             .templateCountText = summary.templateCountText,
                                             .updateActionEnabled = capabilities.checkForUpdates,
                                         });
    if (status.IsErr()) {
        return Result<void>::Err(std::move(status).TakeError());
    }
    AppendStatusBarIntents(status.Unwrap(), surfaceResult);
    return Result<void>::Ok();
}

} // namespace duct::editor::project_manager
