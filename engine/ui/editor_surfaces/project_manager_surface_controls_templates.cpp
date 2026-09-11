#include "engine/ui/editor_surfaces/project_manager_surface_controls.h"

#include "engine/ui/editor_surfaces/project_manager_surface_controls_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/editor_surfaces/project_manager_surface_layout.h"
#include "engine/ui/editor_widgets/duct_card.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <string>
#include <utility>

namespace duct::editor::project_manager {

using namespace detail::controls;

auto DrawTemplateCard(const CanvasContext& context, const TemplateCardDesc& desc)
    -> Result<TemplateCardResult> {
    auto card = editor_widgets::Card(*context.dgui, context.canvas,
                                     editor_widgets::CardDesc{
                                         .id = dgui::Id{.value = desc.stableId},
                                         .rect = dgui::Rect{.min = desc.min, .max = desc.max},
                                         .kind = editor_widgets::CardKind::ProjectManagerTemplate,
                                         .selected = desc.selected,
                                         .scale = context.uiScale,
                                     });
    if (card.IsErr()) {
        return Result<TemplateCardResult>::Err(std::move(card).TakeError());
    }
    const bool clicked = card.Unwrap().interaction.pressed;

    const dgui::Vec2 previewMin{desc.min.x + Scaled(context, 10.0F),
                                desc.min.y + Scaled(context, 10.0F)};
    const dgui::Vec2 previewMax{desc.max.x - Scaled(context, 10.0F),
                                previewMin.y + desc.previewHeight};
    DUCT_TRY(context.canvas.AddRectFilled(previewMin, previewMax, context.colors.metadata,
                                          Scaled(context, 4.0F)));
    DUCT_TRY(context.canvas.AddRect(previewMin, previewMax, context.colors.border,
                                    Scaled(context, 4.0F)));

    const float textLeft = desc.min.x + Scaled(context, 14.0F);
    const float textRight = desc.max.x - Scaled(context, 14.0F);
    const float titleY = previewMax.y + Scaled(context, 14.0F);
    DUCT_TRY(DrawClippedText(context.canvas, context.fonts.ui, dgui::Vec2{textLeft, titleY},
                             context.colors.text, desc.name, dgui::Vec2{textLeft, desc.min.y},
                             dgui::Vec2{textRight, desc.max.y}));
    DUCT_TRY(DrawClippedText(context.canvas, context.fonts.small,
                             dgui::Vec2{textLeft, titleY + Scaled(context, 31.0F)},
                             context.colors.secondary, desc.descriptionLine1,
                             dgui::Vec2{textLeft, desc.min.y}, dgui::Vec2{textRight, desc.max.y}));
    DUCT_TRY(DrawClippedText(context.canvas, context.fonts.small,
                             dgui::Vec2{textLeft, titleY + Scaled(context, 51.0F)},
                             context.colors.secondary, desc.descriptionLine2,
                             dgui::Vec2{textLeft, desc.min.y}, dgui::Vec2{textRight, desc.max.y}));

    float tagX = textLeft;
    for (const TagDesc& tag : desc.tags) {
        DUCT_TRY(DrawBadge(context, tag.label, tag.tone,
                           dgui::Vec2{tagX, desc.max.y - Scaled(context, 38.0F)}));
        tagX += BadgeWidth(context, tag.label) + Scaled(context, 8.0F);
    }

    return Result<TemplateCardResult>::Ok(TemplateCardResult{.clicked = clicked});
}

auto DrawTemplateToolbar(const CanvasContext& context, const TemplateToolbarDesc& desc)
    -> Result<TemplateToolbarResult> {
    TemplateToolbarResult result{.filter = std::clamp(desc.filter, 0, 2)};
    DUCT_TRY(context.canvas.AddRectFilled(desc.min, desc.max, context.colors.toolbar));

    auto toolbar = ResolveTemplateToolbarLayout((desc.max.x - desc.min.x) / context.uiScale.Value(),
                                                desc.responsiveClass);
    if (toolbar.IsErr()) {
        return Result<TemplateToolbarResult>::Err(std::move(toolbar).TakeError());
    }
    auto controls = toolbar.Unwrap();
    controls.allFilter = ScaleRect(controls.allFilter, context.uiScale);
    controls.builtInFilter = ScaleRect(controls.builtInFilter, context.uiScale);
    controls.customFilter = ScaleRect(controls.customFilter, context.uiScale);
    controls.search = ScaleRect(controls.search, context.uiScale);
    const auto controlMin = [desc](const Rect& rect) {
        return dgui::Vec2{desc.min.x + rect.x, desc.min.y + rect.y};
    };
    const auto controlMax = [desc](const Rect& rect) {
        return dgui::Vec2{desc.min.x + rect.x + rect.width, desc.min.y + rect.y + rect.height};
    };

    struct Filter {
        const char* stableId;
        const char* label;
        int value;
        Rect rect;
    };
    const Filter filters[] = {
        {"pm_template_filter_all", "All", 0, controls.allFilter},
        {"pm_template_filter_builtin", "Built-in", 1, controls.builtInFilter},
        {"pm_template_filter_custom", "Custom", 2, controls.customFilter},
    };
    for (const Filter& filter : filters) {
        auto clicked = DrawFilterAction(
            context, FilterActionDesc{
                         .stableId = filter.stableId,
                         .label = filter.label,
                         .selected = result.filter == filter.value,
                         .min = controlMin(filter.rect),
                         .max = controlMax(filter.rect),
                         .semantics = {.role = editor_widgets::ActionRole::Utility},
                     });
        if (clicked.IsErr()) {
            return Result<TemplateToolbarResult>::Err(std::move(clicked).TakeError());
        }
        if (clicked.Unwrap()) {
            result.filter = filter.value;
        }
    }

    auto search = DrawSearchField(context, "pm.templates.search", "Search templates...",
                                  desc.searchBuffer, desc.searchBufferSize,
                                  controlMin(controls.search), controlMax(controls.search));
    if (search.IsErr()) {
        return Result<TemplateToolbarResult>::Err(std::move(search).TakeError());
    }
    return Result<TemplateToolbarResult>::Ok(result);
}

auto DrawTemplateDetail(const CanvasContext& context, const TemplateDetailDesc& desc)
    -> Result<TemplateDetailResult> {
    TemplateDetailResult result{};
    if (desc.drawer) {
        DUCT_TRY(context.canvas.AddRectFilled(desc.drawerMaskMin, desc.drawerMaskMax,
                                              context.colors.dimOverlay));
        auto maskHit = context.canvas.HitTarget(dgui::HitTargetDesc{
            .id = dgui::Id{.value = "pm.template_detail.drawer_mask"},
            .rect = dgui::Rect{.min = desc.drawerMaskMin, .max = desc.drawerMaskMax},
        });
        if (maskHit.IsErr()) {
            return Result<TemplateDetailResult>::Err(std::move(maskHit).TakeError());
        }
        if (maskHit.Unwrap().pressed) {
            result.closeDrawer = true;
            return Result<TemplateDetailResult>::Ok(result);
        }
    }
    DUCT_TRY(context.canvas.AddRectFilled(desc.min, desc.max, context.colors.panel,
                                          Scaled(context, 5.0F)));
    DUCT_TRY(
        context.canvas.AddRect(desc.min, desc.max, context.colors.border, Scaled(context, 5.0F)));
    if (desc.drawer) {
        const dgui::Vec2 closeMin{desc.max.x - Scaled(context, 44.0F),
                                  desc.min.y + Scaled(context, 12.0F)};
        const dgui::Vec2 closeMax{closeMin.x + Scaled(context, 28.0F),
                                  closeMin.y + Scaled(context, 28.0F)};
        auto closeHit = context.canvas.HitTarget(dgui::HitTargetDesc{
            .id = dgui::Id{.value = "pm.template_detail.close_drawer"},
            .rect = dgui::Rect{.min = closeMin, .max = closeMax},
        });
        if (closeHit.IsErr()) {
            return Result<TemplateDetailResult>::Err(std::move(closeHit).TakeError());
        }
        if (closeHit.Unwrap().hovered) {
            DUCT_TRY(context.canvas.AddRectFilled(closeMin, closeMax, context.colors.controlHover,
                                                  Scaled(context, 4.0F)));
        }
        auto closeIcon = DrawIcon(
            context, ui_theme::EditorIconRole::ChromeClose,
            dgui::Vec2{closeMin.x + Scaled(context, 4.0F), closeMin.y + Scaled(context, 4.0F)},
            dgui::Vec2{closeMax.x - Scaled(context, 4.0F), closeMax.y - Scaled(context, 4.0F)},
            closeHit.Unwrap().hovered ? context.colors.text : context.colors.secondary);
        if (closeIcon.IsErr()) {
            return Result<TemplateDetailResult>::Err(std::move(closeIcon).TakeError());
        }
        if (closeHit.Unwrap().pressed) {
            result.closeDrawer = true;
            return Result<TemplateDetailResult>::Ok(result);
        }
    }
    if (!desc.hasTemplate) {
        DUCT_TRY(DrawText(
            context.canvas, context.fonts.ui,
            dgui::Vec2{desc.min.x + Scaled(context, 20.0F), desc.min.y + Scaled(context, 24.0F)},
            context.colors.secondary, "No template selected"));
        return Result<TemplateDetailResult>::Ok(result);
    }

    auto actionsResult = ResolveTemplateDetailActionsLayout(
        (desc.max.x - desc.min.x) / context.uiScale.Value(),
        (desc.max.y - desc.min.y) / context.uiScale.Value(), desc.customTemplate);
    if (actionsResult.IsErr()) {
        return Result<TemplateDetailResult>::Err(std::move(actionsResult).TakeError());
    }
    auto actions = actionsResult.Unwrap();
    actions.create = ScaleRect(actions.create, context.uiScale);
    actions.openFolder = ScaleRect(actions.openFolder, context.uiScale);
    actions.deleteTemplate = ScaleRect(actions.deleteTemplate, context.uiScale);
    actions.compatibleEngineY *= context.uiScale.Value();
    const auto actionMin = [desc](const Rect& rect) {
        return dgui::Vec2{desc.min.x + rect.x, desc.min.y + rect.y};
    };
    const auto actionMax = [desc](const Rect& rect) {
        return dgui::Vec2{desc.min.x + rect.x + rect.width, desc.min.y + rect.y + rect.height};
    };

    if (desc.max.y - desc.min.y < Scaled(context, 520.0F)) {
        const float compactTextLeft = desc.min.x + Scaled(context, 20.0F);
        DUCT_TRY(DrawClippedText(context.canvas, context.fonts.ui,
                                 dgui::Vec2{compactTextLeft, desc.min.y + Scaled(context, 17.0F)},
                                 context.colors.text, desc.name,
                                 dgui::Vec2{compactTextLeft, desc.min.y},
                                 dgui::Vec2{desc.max.x - Scaled(context, 48.0F), desc.max.y}));
        DUCT_TRY(DrawClippedText(context.canvas, context.fonts.small,
                                 dgui::Vec2{compactTextLeft, desc.min.y + Scaled(context, 48.0F)},
                                 context.colors.secondary, desc.category,
                                 dgui::Vec2{compactTextLeft, desc.min.y},
                                 dgui::Vec2{desc.max.x - Scaled(context, 20.0F), desc.max.y}));
        DUCT_TRY(DrawClippedText(
            context.canvas, context.fonts.small,
            dgui::Vec2{desc.min.x + Scaled(context, 20.0F), desc.min.y + Scaled(context, 82.0F)},
            context.colors.secondary, desc.descriptionLine1,
            dgui::Vec2{desc.min.x + Scaled(context, 20.0F), desc.min.y + Scaled(context, 82.0F)},
            dgui::Vec2{desc.max.x - Scaled(context, 20.0F), desc.min.y + Scaled(context, 102.0F)}));
        DUCT_TRY(DrawClippedText(
            context.canvas, context.fonts.small,
            dgui::Vec2{desc.min.x + Scaled(context, 20.0F), desc.min.y + Scaled(context, 102.0F)},
            context.colors.secondary, desc.descriptionLine2,
            dgui::Vec2{desc.min.x + Scaled(context, 20.0F), desc.min.y + Scaled(context, 102.0F)},
            dgui::Vec2{desc.max.x - Scaled(context, 20.0F), desc.min.y + Scaled(context, 122.0F)}));
        DUCT_TRY(DrawText(
            context.canvas, context.fonts.small,
            dgui::Vec2{desc.min.x + Scaled(context, 20.0F), desc.min.y + Scaled(context, 132.0F)},
            context.colors.secondary, "Includes 4 configured items"));
        const float compatibleY = desc.min.y + actions.compatibleEngineY;
        DUCT_TRY(DrawText(context.canvas, context.fonts.small,
                          dgui::Vec2{desc.min.x + Scaled(context, 20.0F), compatibleY},
                          context.colors.secondary, "Compatible Engine"));
        const dgui::Vec2 versionSize = TextSize(context.fonts.small, desc.engineVersion);
        DUCT_TRY(
            DrawText(context.canvas, context.fonts.small,
                     dgui::Vec2{desc.max.x - Scaled(context, 20.0F) - versionSize.x, compatibleY},
                     context.colors.secondary, desc.engineVersion));
        auto create = DrawActionButton(
            context, ActionButtonDesc{
                         .stableId = "pm_template_create_compact",
                         .label = "Create Project",
                         .iconRole = ui_theme::EditorIconRole::ProjectManagerNewProject,
                         .min = actionMin(actions.create),
                         .max = actionMax(actions.create),
                         .semantics = {.role = editor_widgets::ActionRole::Primary},
                         .enabled = desc.createProjectEnabled,
                     });
        if (create.IsErr()) {
            return Result<TemplateDetailResult>::Err(std::move(create).TakeError());
        }
        result.createProjectClicked = create.Unwrap();
        auto openFolder = DrawActionButton(
            context, ActionButtonDesc{
                         .stableId = "pm_template_open_folder_compact",
                         .label = "Open Template Folder",
                         .iconRole = ui_theme::EditorIconRole::ProjectManagerOpenFolder,
                         .min = actionMin(actions.openFolder),
                         .max = actionMax(actions.openFolder),
                         .semantics = {},
                         .enabled = desc.openTemplateFolderEnabled,
                     });
        if (openFolder.IsErr()) {
            return Result<TemplateDetailResult>::Err(std::move(openFolder).TakeError());
        }
        result.openTemplateFolderClicked = openFolder.Unwrap();
        if (actions.showDelete) {
            auto deleteTemplate = DrawActionButton(
                context,
                ActionButtonDesc{
                    .stableId = "pm_template_delete_compact",
                    .label = "Delete Template",
                    .iconRole = ui_theme::EditorIconRole::ProjectManagerRemove,
                    .min = actionMin(actions.deleteTemplate),
                    .max = actionMax(actions.deleteTemplate),
                    .semantics = {.effect = editor_widgets::ActionEffect::DestructiveEntry},
                    .enabled = desc.deleteTemplateEnabled,
                });
            if (deleteTemplate.IsErr()) {
                return Result<TemplateDetailResult>::Err(std::move(deleteTemplate).TakeError());
            }
            result.deleteTemplateClicked = deleteTemplate.Unwrap();
        }
        return Result<TemplateDetailResult>::Ok(result);
    }

    DUCT_TRY(DrawClippedText(
        context.canvas, context.fonts.heading,
        dgui::Vec2{desc.min.x + Scaled(context, 20.0F), desc.min.y + Scaled(context, 20.0F)},
        context.colors.text, desc.name, dgui::Vec2{desc.min.x + Scaled(context, 20.0F), desc.min.y},
        dgui::Vec2{desc.max.x - Scaled(context, 20.0F), desc.max.y}));
    DUCT_TRY(DrawClippedText(
        context.canvas, context.fonts.small,
        dgui::Vec2{desc.min.x + Scaled(context, 20.0F), desc.min.y + Scaled(context, 54.0F)},
        context.colors.secondary, desc.category,
        dgui::Vec2{desc.min.x + Scaled(context, 20.0F), desc.min.y},
        dgui::Vec2{desc.max.x - Scaled(context, 20.0F), desc.max.y}));

    const dgui::Vec2 previewMin{desc.min.x + Scaled(context, 20.0F),
                                desc.min.y + Scaled(context, 88.0F)};
    const float previewWidth = desc.max.x - desc.min.x - Scaled(context, 40.0F);
    auto previewHeight = ResolveTemplatePreviewHeight(previewWidth);
    if (previewHeight.IsErr()) {
        return Result<TemplateDetailResult>::Err(std::move(previewHeight).TakeError());
    }
    const dgui::Vec2 previewMax{desc.max.x - Scaled(context, 20.0F),
                                previewMin.y + previewHeight.Unwrap()};
    DUCT_TRY(context.canvas.AddRectFilled(previewMin, previewMax, context.colors.metadata,
                                          Scaled(context, 4.0F)));
    DUCT_TRY(context.canvas.AddRect(previewMin, previewMax, context.colors.border,
                                    Scaled(context, 4.0F)));

    const float descriptionY = previewMax.y + Scaled(context, 18.0F);
    DUCT_TRY(DrawClippedText(
        context.canvas, context.fonts.small,
        dgui::Vec2{desc.min.x + Scaled(context, 20.0F), descriptionY}, context.colors.secondary,
        desc.descriptionLine1, dgui::Vec2{desc.min.x + Scaled(context, 20.0F), descriptionY},
        dgui::Vec2{desc.max.x - Scaled(context, 20.0F), descriptionY + Scaled(context, 20.0F)}));
    DUCT_TRY(DrawClippedText(
        context.canvas, context.fonts.small,
        dgui::Vec2{desc.min.x + Scaled(context, 20.0F), descriptionY + Scaled(context, 20.0F)},
        context.colors.secondary, desc.descriptionLine2,
        dgui::Vec2{desc.min.x + Scaled(context, 20.0F), descriptionY + Scaled(context, 20.0F)},
        dgui::Vec2{desc.max.x - Scaled(context, 20.0F), descriptionY + Scaled(context, 40.0F)}));
    const float includesTitleY = descriptionY + Scaled(context, 56.0F);
    DUCT_TRY(DrawText(context.canvas, context.fonts.ui,
                      dgui::Vec2{desc.min.x + Scaled(context, 20.0F), includesTitleY},
                      context.colors.text, "Includes"));

    constexpr std::array<ui_theme::EditorIconRole, 4> kIncludeIcons{
        ui_theme::EditorIconRole::TemplateEmptyProject,
        ui_theme::EditorIconRole::ProjectManagerOpenFolder,
        ui_theme::EditorIconRole::ProjectManagerSettings,
        ui_theme::EditorIconRole::ProjectManagerNewProject,
    };
    float includeY = includesTitleY + Scaled(context, 34.0F);
    for (std::size_t includeIndex = 0; includeIndex < desc.includes.size(); ++includeIndex) {
        const dgui::Vec2 rowMin{desc.min.x + Scaled(context, 20.0F), includeY};
        const dgui::Vec2 rowMax{desc.max.x - Scaled(context, 20.0F),
                                includeY + Scaled(context, 36.0F)};
        DUCT_TRY(context.canvas.AddRectFilled(rowMin, rowMax, context.colors.metadata,
                                              Scaled(context, 2.0F)));
        DUCT_TRY(
            context.canvas.AddRect(rowMin, rowMax, context.colors.border, Scaled(context, 2.0F)));
        const std::size_t iconIndex = std::min(includeIndex, kIncludeIcons.size() - 1U);
        auto includeIcon = DrawIcon(
            context, kIncludeIcons[iconIndex],
            dgui::Vec2{rowMin.x + Scaled(context, 10.0F), rowMin.y + Scaled(context, 9.0F)},
            dgui::Vec2{rowMin.x + Scaled(context, 28.0F), rowMin.y + Scaled(context, 27.0F)},
            context.colors.secondary);
        if (includeIcon.IsErr()) {
            return Result<TemplateDetailResult>::Err(std::move(includeIcon).TakeError());
        }
        DUCT_TRY(DrawClippedText(
            context.canvas, context.fonts.small,
            dgui::Vec2{rowMin.x + Scaled(context, 38.0F), rowMin.y + Scaled(context, 9.0F)},
            context.colors.secondary, desc.includes[includeIndex],
            dgui::Vec2{rowMin.x + Scaled(context, 38.0F), rowMin.y}, rowMax));
        includeY += Scaled(context, 36.0F);
    }

    const float compatibleY = desc.min.y + actions.compatibleEngineY;
    DUCT_TRY(DrawText(context.canvas, context.fonts.small,
                      dgui::Vec2{desc.min.x + Scaled(context, 20.0F), compatibleY},
                      context.colors.secondary, "Compatible Engine"));
    const dgui::Vec2 versionSize = TextSize(context.fonts.small, desc.engineVersion);
    DUCT_TRY(DrawText(context.canvas, context.fonts.small,
                      dgui::Vec2{desc.max.x - Scaled(context, 20.0F) - versionSize.x, compatibleY},
                      context.colors.secondary, desc.engineVersion));
    auto create = DrawActionButton(
        context, ActionButtonDesc{
                     .stableId = "pm_template_create",
                     .label = "Create Project",
                     .iconRole = ui_theme::EditorIconRole::ProjectManagerNewProject,
                     .min = actionMin(actions.create),
                     .max = actionMax(actions.create),
                     .semantics = {.role = editor_widgets::ActionRole::Primary},
                     .enabled = desc.createProjectEnabled,
                 });
    if (create.IsErr()) {
        return Result<TemplateDetailResult>::Err(std::move(create).TakeError());
    }
    result.createProjectClicked = create.Unwrap();
    auto openFolder = DrawActionButton(
        context, ActionButtonDesc{
                     .stableId = "pm_template_open_folder",
                     .label = "Open Template Folder",
                     .iconRole = ui_theme::EditorIconRole::ProjectManagerOpenFolder,
                     .min = actionMin(actions.openFolder),
                     .max = actionMax(actions.openFolder),
                     .semantics = {},
                     .enabled = desc.openTemplateFolderEnabled,
                 });
    if (openFolder.IsErr()) {
        return Result<TemplateDetailResult>::Err(std::move(openFolder).TakeError());
    }
    result.openTemplateFolderClicked = openFolder.Unwrap();
    if (actions.showDelete) {
        auto deleteTemplate = DrawActionButton(
            context, ActionButtonDesc{
                         .stableId = "pm_template_delete",
                         .label = "Delete Template",
                         .iconRole = ui_theme::EditorIconRole::ProjectManagerRemove,
                         .min = actionMin(actions.deleteTemplate),
                         .max = actionMax(actions.deleteTemplate),
                         .semantics = {.effect = editor_widgets::ActionEffect::DestructiveEntry},
                         .enabled = desc.deleteTemplateEnabled,
                     });
        if (deleteTemplate.IsErr()) {
            return Result<TemplateDetailResult>::Err(std::move(deleteTemplate).TakeError());
        }
        result.deleteTemplateClicked = deleteTemplate.Unwrap();
    }
    return Result<TemplateDetailResult>::Ok(result);
}

} // namespace duct::editor::project_manager
