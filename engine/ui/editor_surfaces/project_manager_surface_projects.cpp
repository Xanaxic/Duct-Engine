#include "engine/ui/editor_surfaces/project_manager_surface_internal.h"

#include "engine/ui/editor_surfaces/project_manager_surface_actions_internal.h"

#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <cstddef>
#include <span>
#include <utility>

namespace duct::editor::project_manager {

[[nodiscard]] auto ComposeProjectRow(const DrawContext& context, const SurfaceLayout& layout,
                                     const dgui::Vec2& min, const dgui::Vec2& max,
                                     const ProjectView& project, std::size_t index,
                                     SurfaceState& state) -> Result<void> {
    std::array<TagDesc, 4> tags{};
    for (std::size_t tagIndex = 0; tagIndex < project.tags.size(); ++tagIndex) {
        tags[tagIndex] = TagDesc{
            .label = project.tags[tagIndex].label,
            .tone = project.tags[tagIndex].tone,
        };
    }
    auto row = DrawProjectRow(
        Controls(context), ProjectRowDesc{
                               .stableId = project.stableId.data(),
                               .name = project.name,
                               .path = project.path,
                               .meta = project.meta,
                               .status = project.status,
                               .statusTone = project.statusTone,
                               .tags = std::span<const TagDesc>{tags.data(), project.tags.size()},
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

[[nodiscard]] auto DrawProjectList(const DrawContext& context, const dgui::Vec2& origin,
                                   const SurfaceLayout& layout, const ContentView& content,
                                   std::span<const std::size_t> visible, SurfaceState& state)
    -> Result<void> {
    const dgui::Vec2 min = Min(origin, layout.projectList);
    const dgui::Vec2 max = Max(origin, layout.projectList);
    DUCT_TRY(DrawPanelFrame(Controls(context), min, max, false));
    auto cursor = SetCanvasCursor(context, min);
    if (cursor.IsErr()) {
        return cursor;
    }
    auto childStyleResult =
        dgui::StyleScope::Begin(*context.dgui, dgui::StyleScopeDesc{
                                                   .preset = dgui::StylePreset::ChildList,
                                                   .padding = dgui::Vec2{0.0F, 0.0F},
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
    auto childScopeResult = dgui::ChildScope::Begin(
        *context.dgui, dgui::ChildDesc{
                           .stableId = "pm_visual_project_list",
                           .size = dgui::Vec2{max.x - min.x, max.y - min.y},
                           .border = false,
                           .verticalScrollbarSemanticTarget = "pm.project_list.scrollbar.thumb",
                       });
    if (childScopeResult.IsErr()) {
        return Result<void>::Err(std::move(childScopeResult).TakeError());
    }
    auto childScope = std::move(childScopeResult).Unwrap();
    if (childScope.IsVisible()) {
        auto childBound = BindCurrentWindow(context);
        if (childBound.IsErr()) {
            result = Result<void>::Err(std::move(childBound).TakeError());
        } else {
            const DrawContext child = std::move(childBound).Unwrap();
            if (visible.empty()) {
                if (content.projects.empty()) {
                    DUCT_TRY(DrawEmptyState(child, "No recent projects",
                                            "Create a new project or import an existing",
                                            ".ductproj file to get started.", min, max));
                } else {
                    DUCT_TRY(DrawEmptyState(child, "No matching projects",
                                            "Try a different project name or path.", {}, min, max));
                }
            }
            for (const std::size_t sourceIndex : visible) {
                const dgui::Vec2 rowMin = child.canvas.CursorScreenPosition();
                const float width = child.canvas.ContentRegionAvailable().x;
                const dgui::Vec2 rowMax{rowMin.x + width, rowMin.y + layout.projectRowHeight};
                auto row = ComposeProjectRow(child, layout, rowMin, rowMax,
                                             content.projects[sourceIndex], sourceIndex, state);
                if (row.IsErr()) {
                    result = Result<void>::Err(std::move(row).TakeError());
                    break;
                }
                auto dummy = AddCanvasDummy(child, dgui::Vec2{0.0F, layout.projectRowGap});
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

[[nodiscard]] auto DrawDetailPanel(const DrawContext& context, const dgui::Vec2& origin,
                                   const SurfaceLayout& layout, const ContentView& content,
                                   SurfaceState& state, SurfaceResult& surfaceResult)
    -> Result<void> {
    if (layout.detailIsDrawer && !state.detailDrawerOpen) {
        return Result<void>::Ok();
    }
    const dgui::Vec2 min = Min(origin, layout.detailPanel);
    const dgui::Vec2 max = Max(origin, layout.detailPanel);
    if (content.projects.empty() || state.selectedIndex < 0) {
        DUCT_TRY(DrawPanelFrame(Controls(context), min, max));
        if (content.projects.empty()) {
            DUCT_TRY(DrawEmptyState(context, "No project selected",
                                    "Project details will appear here.", {}, min, max));
        } else {
            DUCT_TRY(DrawEmptyState(context, "No project selected",
                                    "Choose a visible project to view details.", {}, min, max));
        }
        return Result<void>::Ok();
    }
    const int selected =
        std::clamp(state.selectedIndex, 0, static_cast<int>(content.projects.size()) - 1);
    const ProjectView& project = content.projects[static_cast<std::size_t>(selected)];
    auto detail = DrawProjectDetail(
        Controls(context), ProjectDetailDesc{
                               .name = project.name,
                               .path = project.path,
                               .engineVersion = project.engineVersion,
                               .created = project.created,
                               .lastEdited = project.lastEdited,
                               .projectType = project.projectType,
                               .min = min,
                               .max = max,
                               .drawerMaskMin = dgui::Vec2{origin.x, min.y},
                               .drawerMaskMax = dgui::Vec2{min.x, max.y},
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
    AppendProjectDetailIntents(detail.Unwrap(), project.stableId, surfaceResult);
    if (detail.Unwrap().saveTemplateClicked) {
        OpenSaveTemplateModal(content, state, selected);
    }
    if (detail.Unwrap().removeProjectClicked) {
        OpenConfirmationModal(state, Confirmation::RemoveProject, selected);
    }
    return Result<void>::Ok();
}

} // namespace duct::editor::project_manager
