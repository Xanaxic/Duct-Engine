#include "engine/ui/editor_surfaces/project_manager_surface_internal.h"

#include "engine/ui/editor_surfaces/project_manager_surface_actions_internal.h"

#include <algorithm>
#include <cstddef>
#include <span>
#include <utility>

namespace duct::editor::detail {

[[nodiscard]] auto DrawProjectRow(const DrawContext& context,
                                  const ProjectManagerSurfaceLayout& layout,
                                  const dgui::DguiVec2& min, const dgui::DguiVec2& max,
                                  const ProjectManagerProjectView& project, std::size_t index,
                                  ProjectManagerSurfaceState& state) -> Result<void> {
    std::array<ProjectManagerTagDesc, 4> tags{};
    for (std::size_t tagIndex = 0; tagIndex < project.tags.size(); ++tagIndex) {
        tags[tagIndex] = ProjectManagerTagDesc{
            .label = project.tags[tagIndex].label,
            .tone = project.tags[tagIndex].tone,
        };
    }
    auto row = DrawProjectManagerProjectRow(
        Controls(context),
        ProjectManagerProjectRowDesc{
            .stableId = project.stableId.data(),
            .name = project.name,
            .path = project.path,
            .meta = project.meta,
            .status = project.status,
            .statusTone = project.statusTone,
            .tags = std::span<const ProjectManagerTagDesc>{tags.data(), project.tags.size()},
            .min = min,
            .max = max,
            .responsiveClass = layout.responsiveClass,
            .thumbnailSize = layout.thumbnailSize,
            .favorite = project.favorite,
            .missingPath = project.missingPath,
            .selected = state.selectedIndex == static_cast<int>(index),
            .showLowPriorityMeta = layout.showLowPriorityMeta,
        });
    if (row.IsErr()) {
        return Result<void>::Err(std::move(row).TakeError());
    }
    if (row.Unwrap().clicked) {
        state.selectedIndex = static_cast<int>(index);
        if (layout.detailIsDrawer) {
            state.detailDrawerOpen = true;
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawProjectList(const DrawContext& context, const dgui::DguiVec2& origin,
                                   const ProjectManagerSurfaceLayout& layout,
                                   const ProjectManagerContentView& content,
                                   std::span<const std::size_t> visible,
                                   ProjectManagerSurfaceState& state) -> Result<void> {
    const dgui::DguiVec2 min = Min(origin, layout.projectList);
    const dgui::DguiVec2 max = Max(origin, layout.projectList);
    DrawProjectManagerPanelFrame(Controls(context), min, max, false);
    auto cursor = SetCanvasCursor(context, min);
    if (cursor.IsErr()) {
        return cursor;
    }
    auto childStyleResult = dgui::DguiStyleScope::Begin(
        *context.dgui, dgui::DguiStyleScopeDesc{
                           .preset = dgui::DguiStylePreset::ChildList,
                           .padding = dgui::DguiVec2{0.0F, 0.0F},
                           .firstColor = context.colors.modal,
                           .secondColor = context.colors.modalSidebarInset,
                           .thirdColor = context.colors.scrollbarGrab,
                           .fourthColor = context.colors.modalAccentHover,
                       });
    if (childStyleResult.IsErr()) {
        return Result<void>::Err(std::move(childStyleResult).TakeError());
    }
    auto childStyle = std::move(childStyleResult).Unwrap();
    auto result = Result<void>::Ok();
    auto childScopeResult = dgui::DguiChildScope::Begin(
        *context.dgui, dgui::DguiChildDesc{
                           .stableId = "pm_visual_project_list",
                           .size = dgui::DguiVec2{max.x - min.x, max.y - min.y},
                           .border = false,
                           .verticalScrollbarSemanticTarget = "pm.project_list.scrollbar.thumb",
                       });
    if (childScopeResult.IsErr()) {
        return Result<void>::Err(std::move(childScopeResult).TakeError());
    }
    auto childScope = std::move(childScopeResult).Unwrap();
    if (childScope.IsVisible()) {
        auto childBound = BindDrawContextToCurrentWindow(context);
        if (childBound.IsErr()) {
            result = Result<void>::Err(std::move(childBound).TakeError());
        } else {
            const DrawContext child = std::move(childBound).Unwrap();
            if (visible.empty()) {
                if (content.projects.empty()) {
                    DrawEmptyState(child, "No recent projects",
                                   "Create a new project or import an existing",
                                   ".ductproj file to get started.", min, max);
                } else {
                    DrawEmptyState(child, "No matching projects",
                                   "Try a different project name or path.", {}, min, max);
                }
            }
            for (const std::size_t sourceIndex : visible) {
                const dgui::DguiVec2 rowMin = child.canvas.CursorScreenPosition();
                const float width = child.canvas.ContentRegionAvailable().x;
                const dgui::DguiVec2 rowMax{rowMin.x + width, rowMin.y + layout.projectRowHeight};
                auto row = DrawProjectRow(child, layout, rowMin, rowMax,
                                          content.projects[sourceIndex], sourceIndex, state);
                if (row.IsErr()) {
                    result = Result<void>::Err(std::move(row).TakeError());
                    break;
                }
                auto dummy = AddCanvasDummy(child, dgui::DguiVec2{0.0F, layout.projectRowGap});
                if (dummy.IsErr()) {
                    result = dummy;
                    break;
                }
            }
        }
    }
    CloseDguiScope(childScope, result);
    CloseDguiScope(childStyle, result);
    return result;
}

[[nodiscard]] auto DrawDetailPanel(const DrawContext& context, const dgui::DguiVec2& origin,
                                   const ProjectManagerSurfaceLayout& layout,
                                   const ProjectManagerContentView& content,
                                   ProjectManagerSurfaceState& state,
                                   ProjectManagerSurfaceResult& surfaceResult) -> Result<void> {
    if (layout.detailIsDrawer && !state.detailDrawerOpen) {
        return Result<void>::Ok();
    }
    const dgui::DguiVec2 min = Min(origin, layout.detailPanel);
    const dgui::DguiVec2 max = Max(origin, layout.detailPanel);
    if (content.projects.empty() || state.selectedIndex < 0) {
        DrawProjectManagerPanelFrame(Controls(context), min, max);
        if (content.projects.empty()) {
            DrawEmptyState(context, "No project selected", "Project details will appear here.", {},
                           min, max);
        } else {
            DrawEmptyState(context, "No project selected",
                           "Choose a visible project to view details.", {}, min, max);
        }
        return Result<void>::Ok();
    }
    const int selected =
        std::clamp(state.selectedIndex, 0, static_cast<int>(content.projects.size()) - 1);
    const ProjectManagerProjectView& project = content.projects[static_cast<std::size_t>(selected)];
    auto detail = DrawProjectManagerProjectDetail(
        Controls(context), ProjectManagerProjectDetailDesc{
                               .name = project.name,
                               .path = project.path,
                               .engineVersion = project.engineVersion,
                               .created = project.created,
                               .lastEdited = project.lastEdited,
                               .projectType = project.projectType,
                               .min = min,
                               .max = max,
                               .drawerMaskMin = dgui::DguiVec2{origin.x, min.y},
                               .drawerMaskMax = dgui::DguiVec2{min.x, max.y},
                               .drawer = layout.detailIsDrawer,
                               .openProjectEnabled = content.capabilities.openProject,
                               .openProjectFolderEnabled = content.capabilities.openProjectFolder,
                               .duplicateProjectEnabled = content.capabilities.duplicateProject,
                               .saveTemplateEnabled = content.capabilities.saveProjectAsTemplate,
                               .renameProjectEnabled = content.capabilities.renameProject,
                               .removeProjectEnabled = content.capabilities.removeProject,
                           });
    if (detail.IsErr()) {
        return Result<void>::Err(std::move(detail).TakeError());
    }
    if (detail.Unwrap().closeDrawer) {
        state.detailDrawerOpen = false;
    }
    AppendProjectManagerProjectDetailIntents(detail.Unwrap(), project.stableId, surfaceResult);
    if (detail.Unwrap().saveTemplateClicked) {
        OpenSaveTemplateModal(content, state, selected);
    }
    if (detail.Unwrap().removeProjectClicked) {
        OpenConfirmationModal(state, ProjectManagerConfirmation::RemoveProject, selected);
    }
    return Result<void>::Ok();
}

} // namespace duct::editor::detail
