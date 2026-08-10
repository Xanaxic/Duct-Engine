#include "engine/ui/editor_surfaces/project_manager_surface_controls.h"

#include "engine/ui/editor_surfaces/project_manager_surface_controls_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/editor_surfaces/project_manager_surface_layout.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <string>
#include <utility>

namespace duct::editor {

using namespace detail::controls;

auto DrawProjectManagerTemplateCard(const ProjectManagerCanvasContext& context,
                                    const ProjectManagerTemplateCardDesc& desc)
    -> Result<ProjectManagerTemplateCardResult> {
    auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .id = dgui::DguiId{.value = desc.stableId},
        .rect = dgui::DguiRect{.min = desc.min, .max = desc.max},
    });
    if (hit.IsErr()) {
        return Result<ProjectManagerTemplateCardResult>::Err(std::move(hit).TakeError());
    }
    const bool clicked = hit.Unwrap().pressed;
    const bool hovered = hit.Unwrap().hovered;

    context.canvas
        .AddRectFilled(desc.min, desc.max, hovered ? context.colors.cardHover : context.colors.card,
                       5.0F)
        .Unwrap();
    context.canvas
        .AddRect(desc.min, desc.max, desc.selected ? context.colors.accent : context.colors.border,
                 5.0F, desc.selected ? 1.5F : 1.0F)
        .Unwrap();

    const dgui::DguiVec2 previewMin{desc.min.x + 10.0F, desc.min.y + 10.0F};
    const dgui::DguiVec2 previewMax{desc.max.x - 10.0F, previewMin.y + desc.previewHeight};
    context.canvas.AddRectFilled(previewMin, previewMax, context.colors.metadata, 4.0F).Unwrap();
    context.canvas.AddRect(previewMin, previewMax, context.colors.border, 4.0F).Unwrap();

    const float textLeft = desc.min.x + 14.0F;
    const float textRight = desc.max.x - 14.0F;
    const float titleY = previewMax.y + 14.0F;
    DrawClippedText(context.canvas, context.fonts.ui, dgui::DguiVec2{textLeft, titleY},
                    context.colors.text, desc.name, dgui::DguiVec2{textLeft, desc.min.y},
                    dgui::DguiVec2{textRight, desc.max.y});
    DrawClippedText(context.canvas, context.fonts.small, dgui::DguiVec2{textLeft, titleY + 31.0F},
                    context.colors.secondary, desc.descriptionLine1,
                    dgui::DguiVec2{textLeft, desc.min.y}, dgui::DguiVec2{textRight, desc.max.y});
    DrawClippedText(context.canvas, context.fonts.small, dgui::DguiVec2{textLeft, titleY + 51.0F},
                    context.colors.secondary, desc.descriptionLine2,
                    dgui::DguiVec2{textLeft, desc.min.y}, dgui::DguiVec2{textRight, desc.max.y});

    float tagX = textLeft;
    for (const ProjectManagerTagDesc& tag : desc.tags) {
        DrawProjectManagerBadge(context, tag.label, tag.tone,
                                dgui::DguiVec2{tagX, desc.max.y - 38.0F});
        tagX += ProjectManagerBadgeWidth(context, tag.label) + 8.0F;
    }

    return Result<ProjectManagerTemplateCardResult>::Ok(
        ProjectManagerTemplateCardResult{.clicked = clicked});
}

auto DrawProjectManagerTemplateToolbar(const ProjectManagerCanvasContext& context,
                                       const ProjectManagerTemplateToolbarDesc& desc)
    -> Result<ProjectManagerTemplateToolbarResult> {
    ProjectManagerTemplateToolbarResult result{.filter = std::clamp(desc.filter, 0, 2)};
    context.canvas.AddRectFilled(desc.min, desc.max, context.colors.toolbar).Unwrap();

    auto toolbar =
        ResolveProjectManagerTemplateToolbarLayout(desc.max.x - desc.min.x, desc.responsiveClass);
    if (toolbar.IsErr()) {
        return Result<ProjectManagerTemplateToolbarResult>::Err(std::move(toolbar).TakeError());
    }
    const auto controls = toolbar.Unwrap();
    const auto controlMin = [desc](const ProjectManagerRect& rect) {
        return dgui::DguiVec2{desc.min.x + rect.x, desc.min.y + rect.y};
    };
    const auto controlMax = [desc](const ProjectManagerRect& rect) {
        return dgui::DguiVec2{desc.min.x + rect.x + rect.width, desc.min.y + rect.y + rect.height};
    };

    struct Filter {
        const char* stableId;
        const char* label;
        int value;
        ProjectManagerRect rect;
    };
    const Filter filters[] = {
        {"pm_template_filter_all", "All", 0, controls.allFilter},
        {"pm_template_filter_builtin", "Built-in", 1, controls.builtInFilter},
        {"pm_template_filter_custom", "Custom", 2, controls.customFilter},
    };
    for (const Filter& filter : filters) {
        auto clicked =
            DrawProjectManagerFilterAction(context, ProjectManagerFilterActionDesc{
                                                        .stableId = filter.stableId,
                                                        .label = filter.label,
                                                        .selected = result.filter == filter.value,
                                                        .min = controlMin(filter.rect),
                                                        .max = controlMax(filter.rect),
                                                    });
        if (clicked.IsErr()) {
            return Result<ProjectManagerTemplateToolbarResult>::Err(std::move(clicked).TakeError());
        }
        if (clicked.Unwrap()) {
            result.filter = filter.value;
        }
    }

    auto search = DrawProjectManagerSearchField(
        context, "pm.templates.search", "Search templates...", desc.searchBuffer,
        desc.searchBufferSize, controlMin(controls.search), controlMax(controls.search));
    if (search.IsErr()) {
        return Result<ProjectManagerTemplateToolbarResult>::Err(std::move(search).TakeError());
    }
    return Result<ProjectManagerTemplateToolbarResult>::Ok(result);
}

auto DrawProjectManagerTemplateDetail(const ProjectManagerCanvasContext& context,
                                      const ProjectManagerTemplateDetailDesc& desc)
    -> Result<ProjectManagerTemplateDetailResult> {
    ProjectManagerTemplateDetailResult result{};
    if (desc.drawer) {
        context.canvas
            .AddRectFilled(desc.drawerMaskMin, desc.drawerMaskMax, context.colors.dimOverlay)
            .Unwrap();
        auto maskHit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
            .id = dgui::DguiId{.value = "pm.template_detail.drawer_mask"},
            .rect = dgui::DguiRect{.min = desc.drawerMaskMin, .max = desc.drawerMaskMax},
        });
        if (maskHit.IsErr()) {
            return Result<ProjectManagerTemplateDetailResult>::Err(std::move(maskHit).TakeError());
        }
        if (maskHit.Unwrap().pressed) {
            result.closeDrawer = true;
            return Result<ProjectManagerTemplateDetailResult>::Ok(result);
        }
    }
    context.canvas.AddRectFilled(desc.min, desc.max, context.colors.panel, 5.0F).Unwrap();
    context.canvas.AddRect(desc.min, desc.max, context.colors.border, 5.0F).Unwrap();
    if (desc.drawer) {
        const dgui::DguiVec2 closeMin{desc.max.x - 44.0F, desc.min.y + 12.0F};
        const dgui::DguiVec2 closeMax{closeMin.x + 28.0F, closeMin.y + 28.0F};
        auto closeHit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
            .id = dgui::DguiId{.value = "pm.template_detail.close_drawer"},
            .rect = dgui::DguiRect{.min = closeMin, .max = closeMax},
        });
        if (closeHit.IsErr()) {
            return Result<ProjectManagerTemplateDetailResult>::Err(std::move(closeHit).TakeError());
        }
        if (closeHit.Unwrap().hovered) {
            context.canvas.AddRectFilled(closeMin, closeMax, context.colors.controlHover, 4.0F)
                .Unwrap();
        }
        auto closeIcon =
            DrawIcon(context, ui_theme::EditorIconRole::ChromeClose,
                     dgui::DguiVec2{closeMin.x + 4.0F, closeMin.y + 4.0F},
                     dgui::DguiVec2{closeMax.x - 4.0F, closeMax.y - 4.0F},
                     closeHit.Unwrap().hovered ? context.colors.text : context.colors.secondary);
        if (closeIcon.IsErr()) {
            return Result<ProjectManagerTemplateDetailResult>::Err(
                std::move(closeIcon).TakeError());
        }
        if (closeHit.Unwrap().pressed) {
            result.closeDrawer = true;
            return Result<ProjectManagerTemplateDetailResult>::Ok(result);
        }
    }
    if (!desc.hasTemplate) {
        DrawText(context.canvas, context.fonts.ui,
                 dgui::DguiVec2{desc.min.x + 20.0F, desc.min.y + 24.0F}, context.colors.secondary,
                 "No template selected");
        return Result<ProjectManagerTemplateDetailResult>::Ok(result);
    }

    auto actionsResult = ResolveProjectManagerTemplateDetailActionsLayout(
        desc.max.x - desc.min.x, desc.max.y - desc.min.y, desc.customTemplate);
    if (actionsResult.IsErr()) {
        return Result<ProjectManagerTemplateDetailResult>::Err(
            std::move(actionsResult).TakeError());
    }
    const auto actions = actionsResult.Unwrap();
    const auto actionMin = [desc](const ProjectManagerRect& rect) {
        return dgui::DguiVec2{desc.min.x + rect.x, desc.min.y + rect.y};
    };
    const auto actionMax = [desc](const ProjectManagerRect& rect) {
        return dgui::DguiVec2{desc.min.x + rect.x + rect.width, desc.min.y + rect.y + rect.height};
    };

    if (desc.max.y - desc.min.y < 520.0F) {
        const float compactTextLeft = desc.min.x + 20.0F;
        DrawClippedText(context.canvas, context.fonts.ui,
                        dgui::DguiVec2{compactTextLeft, desc.min.y + 17.0F}, context.colors.text,
                        desc.name, dgui::DguiVec2{compactTextLeft, desc.min.y},
                        dgui::DguiVec2{desc.max.x - 48.0F, desc.max.y});
        DrawClippedText(context.canvas, context.fonts.small,
                        dgui::DguiVec2{compactTextLeft, desc.min.y + 48.0F},
                        context.colors.secondary, desc.category,
                        dgui::DguiVec2{compactTextLeft, desc.min.y},
                        dgui::DguiVec2{desc.max.x - 20.0F, desc.max.y});
        DrawClippedText(context.canvas, context.fonts.small,
                        dgui::DguiVec2{desc.min.x + 20.0F, desc.min.y + 82.0F},
                        context.colors.secondary, desc.descriptionLine1,
                        dgui::DguiVec2{desc.min.x + 20.0F, desc.min.y + 82.0F},
                        dgui::DguiVec2{desc.max.x - 20.0F, desc.min.y + 102.0F});
        DrawClippedText(context.canvas, context.fonts.small,
                        dgui::DguiVec2{desc.min.x + 20.0F, desc.min.y + 102.0F},
                        context.colors.secondary, desc.descriptionLine2,
                        dgui::DguiVec2{desc.min.x + 20.0F, desc.min.y + 102.0F},
                        dgui::DguiVec2{desc.max.x - 20.0F, desc.min.y + 122.0F});
        DrawText(context.canvas, context.fonts.small,
                 dgui::DguiVec2{desc.min.x + 20.0F, desc.min.y + 132.0F}, context.colors.secondary,
                 "Includes 4 configured items");
        const float compatibleY = desc.min.y + actions.compatibleEngineY;
        DrawText(context.canvas, context.fonts.small,
                 dgui::DguiVec2{desc.min.x + 20.0F, compatibleY}, context.colors.secondary,
                 "Compatible Engine");
        const dgui::DguiVec2 versionSize = TextSize(context.fonts.small, desc.engineVersion);
        DrawText(context.canvas, context.fonts.small,
                 dgui::DguiVec2{desc.max.x - 20.0F - versionSize.x, compatibleY},
                 context.colors.secondary, desc.engineVersion);
        auto create = DrawProjectManagerActionButton(
            context, ProjectManagerActionButtonDesc{
                         .stableId = "pm_template_create_compact",
                         .label = "Create Project",
                         .iconRole = ui_theme::EditorIconRole::ProjectManagerNewProject,
                         .min = actionMin(actions.create),
                         .max = actionMax(actions.create),
                         .tone = ProjectManagerButtonTone::Primary,
                         .enabled = desc.createProjectEnabled,
                     });
        if (create.IsErr()) {
            return Result<ProjectManagerTemplateDetailResult>::Err(std::move(create).TakeError());
        }
        result.createProjectClicked = create.Unwrap();
        auto openFolder = DrawProjectManagerActionButton(
            context, ProjectManagerActionButtonDesc{
                         .stableId = "pm_template_open_folder_compact",
                         .label = "Open Template Folder",
                         .iconRole = ui_theme::EditorIconRole::ProjectManagerOpenFolder,
                         .min = actionMin(actions.openFolder),
                         .max = actionMax(actions.openFolder),
                         .tone = ProjectManagerButtonTone::Secondary,
                         .enabled = desc.openTemplateFolderEnabled,
                     });
        if (openFolder.IsErr()) {
            return Result<ProjectManagerTemplateDetailResult>::Err(
                std::move(openFolder).TakeError());
        }
        result.openTemplateFolderClicked = openFolder.Unwrap();
        if (actions.showDelete) {
            auto deleteTemplate = DrawProjectManagerActionButton(
                context, ProjectManagerActionButtonDesc{
                             .stableId = "pm_template_delete_compact",
                             .label = "Delete Template",
                             .iconRole = ui_theme::EditorIconRole::ProjectManagerRemove,
                             .min = actionMin(actions.deleteTemplate),
                             .max = actionMax(actions.deleteTemplate),
                             .tone = ProjectManagerButtonTone::Danger,
                             .enabled = desc.deleteTemplateEnabled,
                         });
            if (deleteTemplate.IsErr()) {
                return Result<ProjectManagerTemplateDetailResult>::Err(
                    std::move(deleteTemplate).TakeError());
            }
            result.deleteTemplateClicked = deleteTemplate.Unwrap();
        }
        return Result<ProjectManagerTemplateDetailResult>::Ok(result);
    }

    DrawClippedText(context.canvas, context.fonts.heading,
                    dgui::DguiVec2{desc.min.x + 20.0F, desc.min.y + 20.0F}, context.colors.text,
                    desc.name, dgui::DguiVec2{desc.min.x + 20.0F, desc.min.y},
                    dgui::DguiVec2{desc.max.x - 20.0F, desc.max.y});
    DrawClippedText(
        context.canvas, context.fonts.small, dgui::DguiVec2{desc.min.x + 20.0F, desc.min.y + 54.0F},
        context.colors.secondary, desc.category, dgui::DguiVec2{desc.min.x + 20.0F, desc.min.y},
        dgui::DguiVec2{desc.max.x - 20.0F, desc.max.y});

    const dgui::DguiVec2 previewMin{desc.min.x + 20.0F, desc.min.y + 88.0F};
    const float previewWidth = desc.max.x - desc.min.x - 40.0F;
    auto previewHeight = ResolveProjectManagerTemplatePreviewHeight(previewWidth);
    if (previewHeight.IsErr()) {
        return Result<ProjectManagerTemplateDetailResult>::Err(
            std::move(previewHeight).TakeError());
    }
    const dgui::DguiVec2 previewMax{desc.max.x - 20.0F, previewMin.y + previewHeight.Unwrap()};
    context.canvas.AddRectFilled(previewMin, previewMax, context.colors.metadata, 4.0F).Unwrap();
    context.canvas.AddRect(previewMin, previewMax, context.colors.border, 4.0F).Unwrap();

    const float descriptionY = previewMax.y + 18.0F;
    DrawClippedText(context.canvas, context.fonts.small,
                    dgui::DguiVec2{desc.min.x + 20.0F, descriptionY}, context.colors.secondary,
                    desc.descriptionLine1, dgui::DguiVec2{desc.min.x + 20.0F, descriptionY},
                    dgui::DguiVec2{desc.max.x - 20.0F, descriptionY + 20.0F});
    DrawClippedText(context.canvas, context.fonts.small,
                    dgui::DguiVec2{desc.min.x + 20.0F, descriptionY + 20.0F},
                    context.colors.secondary, desc.descriptionLine2,
                    dgui::DguiVec2{desc.min.x + 20.0F, descriptionY + 20.0F},
                    dgui::DguiVec2{desc.max.x - 20.0F, descriptionY + 40.0F});
    const float includesTitleY = descriptionY + 56.0F;
    DrawText(context.canvas, context.fonts.ui, dgui::DguiVec2{desc.min.x + 20.0F, includesTitleY},
             context.colors.text, "Includes");

    constexpr std::array<ui_theme::EditorIconRole, 4> kIncludeIcons{
        ui_theme::EditorIconRole::TemplateEmptyProject,
        ui_theme::EditorIconRole::ProjectManagerOpenFolder,
        ui_theme::EditorIconRole::ProjectManagerSettings,
        ui_theme::EditorIconRole::ProjectManagerNewProject,
    };
    float includeY = includesTitleY + 34.0F;
    for (std::size_t includeIndex = 0; includeIndex < desc.includes.size(); ++includeIndex) {
        const dgui::DguiVec2 rowMin{desc.min.x + 20.0F, includeY};
        const dgui::DguiVec2 rowMax{desc.max.x - 20.0F, includeY + 36.0F};
        context.canvas.AddRectFilled(rowMin, rowMax, context.colors.metadata, 2.0F).Unwrap();
        context.canvas.AddRect(rowMin, rowMax, context.colors.border, 2.0F).Unwrap();
        const std::size_t iconIndex = std::min(includeIndex, kIncludeIcons.size() - 1U);
        auto includeIcon = DrawIcon(
            context, kIncludeIcons[iconIndex], dgui::DguiVec2{rowMin.x + 10.0F, rowMin.y + 9.0F},
            dgui::DguiVec2{rowMin.x + 28.0F, rowMin.y + 27.0F}, context.colors.secondary);
        if (includeIcon.IsErr()) {
            return Result<ProjectManagerTemplateDetailResult>::Err(
                std::move(includeIcon).TakeError());
        }
        DrawClippedText(context.canvas, context.fonts.small,
                        dgui::DguiVec2{rowMin.x + 38.0F, rowMin.y + 9.0F}, context.colors.secondary,
                        desc.includes[includeIndex], dgui::DguiVec2{rowMin.x + 38.0F, rowMin.y},
                        rowMax);
        includeY += 36.0F;
    }

    const float compatibleY = desc.min.y + actions.compatibleEngineY;
    DrawText(context.canvas, context.fonts.small, dgui::DguiVec2{desc.min.x + 20.0F, compatibleY},
             context.colors.secondary, "Compatible Engine");
    const dgui::DguiVec2 versionSize = TextSize(context.fonts.small, desc.engineVersion);
    DrawText(context.canvas, context.fonts.small,
             dgui::DguiVec2{desc.max.x - 20.0F - versionSize.x, compatibleY},
             context.colors.secondary, desc.engineVersion);
    auto create = DrawProjectManagerActionButton(
        context, ProjectManagerActionButtonDesc{
                     .stableId = "pm_template_create",
                     .label = "Create Project",
                     .iconRole = ui_theme::EditorIconRole::ProjectManagerNewProject,
                     .min = actionMin(actions.create),
                     .max = actionMax(actions.create),
                     .tone = ProjectManagerButtonTone::Primary,
                     .enabled = desc.createProjectEnabled,
                 });
    if (create.IsErr()) {
        return Result<ProjectManagerTemplateDetailResult>::Err(std::move(create).TakeError());
    }
    result.createProjectClicked = create.Unwrap();
    auto openFolder = DrawProjectManagerActionButton(
        context, ProjectManagerActionButtonDesc{
                     .stableId = "pm_template_open_folder",
                     .label = "Open Template Folder",
                     .iconRole = ui_theme::EditorIconRole::ProjectManagerOpenFolder,
                     .min = actionMin(actions.openFolder),
                     .max = actionMax(actions.openFolder),
                     .tone = ProjectManagerButtonTone::Secondary,
                     .enabled = desc.openTemplateFolderEnabled,
                 });
    if (openFolder.IsErr()) {
        return Result<ProjectManagerTemplateDetailResult>::Err(std::move(openFolder).TakeError());
    }
    result.openTemplateFolderClicked = openFolder.Unwrap();
    if (actions.showDelete) {
        auto deleteTemplate = DrawProjectManagerActionButton(
            context, ProjectManagerActionButtonDesc{
                         .stableId = "pm_template_delete",
                         .label = "Delete Template",
                         .iconRole = ui_theme::EditorIconRole::ProjectManagerRemove,
                         .min = actionMin(actions.deleteTemplate),
                         .max = actionMax(actions.deleteTemplate),
                         .tone = ProjectManagerButtonTone::Danger,
                         .enabled = desc.deleteTemplateEnabled,
                     });
        if (deleteTemplate.IsErr()) {
            return Result<ProjectManagerTemplateDetailResult>::Err(
                std::move(deleteTemplate).TakeError());
        }
        result.deleteTemplateClicked = deleteTemplate.Unwrap();
    }
    return Result<ProjectManagerTemplateDetailResult>::Ok(result);
}

} // namespace duct::editor
