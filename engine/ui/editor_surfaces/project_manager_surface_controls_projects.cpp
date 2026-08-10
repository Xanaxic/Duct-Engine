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

auto DrawProjectManagerProjectRow(const ProjectManagerCanvasContext& context,
                                  const ProjectManagerProjectRowDesc& desc)
    -> Result<ProjectManagerProjectRowResult> {
    auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .id = dgui::DguiId{.value = desc.stableId},
        .rect = dgui::DguiRect{.min = desc.min, .max = desc.max},
    });
    if (hit.IsErr()) {
        return Result<ProjectManagerProjectRowResult>::Err(std::move(hit).TakeError());
    }
    const bool clicked = hit.Unwrap().pressed;
    const bool hovered = hit.Unwrap().hovered;

    context.canvas
        .AddRectFilled(desc.min, desc.max, hovered ? context.colors.cardHover : context.colors.card,
                       Scaled(context, 5.0F))
        .Unwrap();
    context.canvas
        .AddRect(desc.min, desc.max, desc.selected ? context.colors.accent : context.colors.border,
                 Scaled(context, 5.0F),
                 desc.selected ? Scaled(context, 1.5F) : Scaled(context, 1.0F))
        .Unwrap();

    const float starSize = Scaled(context, 26.0F);
    const dgui::DguiVec2 starMin{desc.min.x + Scaled(context, 16.0F),
                                 desc.min.y + (desc.max.y - desc.min.y - starSize) * 0.5F};
    auto star = DrawIcon(context,
                         desc.favorite ? ui_theme::EditorIconRole::ProjectManagerFavoriteFilled
                                       : ui_theme::EditorIconRole::ProjectManagerFavoriteOutline,
                         starMin, dgui::DguiVec2{starMin.x + starSize, starMin.y + starSize},
                         desc.favorite ? context.colors.accent : context.colors.muted);
    if (star.IsErr()) {
        return Result<ProjectManagerProjectRowResult>::Err(std::move(star).TakeError());
    }

    const dgui::DguiVec2 thumbMin{desc.min.x + Scaled(context, 64.0F),
                                  desc.min.y +
                                      (desc.max.y - desc.min.y - desc.thumbnailSize) * 0.5F};
    const dgui::DguiVec2 thumbMax{thumbMin.x + desc.thumbnailSize, thumbMin.y + desc.thumbnailSize};
    context.canvas
        .AddRectFilled(thumbMin, thumbMax, context.colors.thumbnail, Scaled(context, 4.0F))
        .Unwrap();
    context.canvas.AddRect(thumbMin, thumbMax, context.colors.border, Scaled(context, 4.0F))
        .Unwrap();
    if (desc.missingPath) {
        const dgui::DguiVec2 folderMin{thumbMin.x + Scaled(context, 38.0F),
                                       thumbMin.y + Scaled(context, 38.0F)};
        auto folder =
            DrawIcon(context, ui_theme::EditorIconRole::ProjectManagerOpenFolder, folderMin,
                     dgui::DguiVec2{folderMin.x + Scaled(context, 36.0F),
                                    folderMin.y + Scaled(context, 36.0F)},
                     context.colors.muted);
        if (folder.IsErr()) {
            return Result<ProjectManagerProjectRowResult>::Err(std::move(folder).TakeError());
        }
        auto warning = DrawIcon(
            context, ui_theme::EditorIconRole::ProjectManagerMissingPath,
            dgui::DguiVec2{thumbMax.x - Scaled(context, 28.0F),
                           thumbMax.y - Scaled(context, 28.0F)},
            dgui::DguiVec2{thumbMax.x - Scaled(context, 4.0F), thumbMax.y - Scaled(context, 4.0F)},
            context.colors.error);
        if (warning.IsErr()) {
            return Result<ProjectManagerProjectRowResult>::Err(std::move(warning).TakeError());
        }
    }

    const float textLeft = thumbMax.x + Scaled(context, 24.0F);
    const float textRight = desc.max.x - Scaled(context, 18.0F);
    const bool wide = desc.responsiveClass == ui::ProjectManagerResponsiveClass::Wide;
    DrawClippedText(context.canvas, context.fonts.heading,
                    dgui::DguiVec2{textLeft, desc.min.y + Scaled(context, wide ? 27.0F : 20.0F)},
                    context.colors.text, desc.name, dgui::DguiVec2{textLeft, desc.min.y},
                    dgui::DguiVec2{textRight, desc.max.y});
    DrawClippedText(context.canvas, context.fonts.ui,
                    dgui::DguiVec2{textLeft, desc.min.y + Scaled(context, wide ? 61.0F : 52.0F)},
                    context.colors.secondary, desc.path, dgui::DguiVec2{textLeft, desc.min.y},
                    dgui::DguiVec2{textRight, desc.max.y});
    if (desc.showLowPriorityMeta) {
        DrawClippedText(context.canvas, context.fonts.small,
                        dgui::DguiVec2{textLeft, desc.min.y + Scaled(context, 104.0F)},
                        context.colors.muted, desc.meta, dgui::DguiVec2{textLeft, desc.min.y},
                        dgui::DguiVec2{textRight, desc.max.y});
    }

    if (!desc.tags.empty()) {
        float totalWidth = 0.0F;
        for (std::size_t i = 0; i < desc.tags.size(); ++i) {
            totalWidth += ProjectManagerBadgeWidth(context, desc.tags[i].label);
            if (i + 1 < desc.tags.size()) {
                totalWidth += Scaled(context, 8.0F);
            }
        }
        float tagX = desc.max.x - Scaled(context, 18.0F) - totalWidth;
        for (const ProjectManagerTagDesc& tag : desc.tags) {
            DrawProjectManagerBadge(
                context, tag.label, tag.tone,
                dgui::DguiVec2{tagX, desc.min.y + Scaled(context, wide ? 76.0F : 68.0F)});
            tagX += ProjectManagerBadgeWidth(context, tag.label) + Scaled(context, 8.0F);
        }
    } else if (!desc.status.empty()) {
        const float width = ProjectManagerBadgeWidth(context, desc.status);
        DrawProjectManagerBadge(context, desc.status, desc.statusTone,
                                dgui::DguiVec2{desc.max.x - Scaled(context, 18.0F) - width,
                                               desc.min.y + Scaled(context, wide ? 76.0F : 68.0F)});
    }

    return Result<ProjectManagerProjectRowResult>::Ok(
        ProjectManagerProjectRowResult{.clicked = clicked});
}

auto DrawProjectManagerProjectToolbar(const ProjectManagerCanvasContext& context,
                                      const ProjectManagerProjectToolbarDesc& desc)
    -> Result<ProjectManagerProjectToolbarResult> {
    if (desc.actions.empty()) {
        return Result<ProjectManagerProjectToolbarResult>::Err(
            ErrorCode::InvalidData, "ProjectManager surface project toolbar requires actions",
            duct::ErrorSubsystem::Editor);
    }
    constexpr std::array<const char*, 3> kDefaultSortItems{"Recently Edited", "Name", "Path"};
    const std::span<const char* const> sortItems =
        desc.sortItems.empty() ? std::span<const char* const>{kDefaultSortItems} : desc.sortItems;
    if (sortItems.size() != 3U) {
        return Result<ProjectManagerProjectToolbarResult>::Err(
            ErrorCode::InvalidData, "ProjectManager project toolbar requires three sort items",
            duct::ErrorSubsystem::Editor);
    }
    ProjectManagerProjectToolbarResult result{.sortPreset = std::clamp(desc.sortPreset, 0, 2)};
    context.canvas.AddRectFilled(desc.min, desc.max, context.colors.toolbar).Unwrap();

    const float top = Scaled(context, 14.0F);
    const float height = Scaled(context, 48.0F);
    float x = desc.min.x + desc.outerMargin;
    for (std::size_t index = 0; index < desc.actions.size(); ++index) {
        const ProjectManagerToolbarActionDesc& action = desc.actions[index];
        const float contentWidth = Scaled(context, kProjectManagerButtonIconSize) +
                                   Scaled(context, kProjectManagerButtonIconTextGap) +
                                   TextSize(context.fonts.ui, action.label).x;
        const float buttonWidth = std::max(
            action.width,
            contentWidth + Scaled(context, kProjectManagerToolbarActionHorizontalPadding) * 2.0F);
        auto button = DrawProjectManagerActionButton(
            context, ProjectManagerActionButtonDesc{
                         .stableId = action.stableId,
                         .label = action.label,
                         .iconRole = action.iconRole,
                         .min = dgui::DguiVec2{x, desc.min.y + top},
                         .max = dgui::DguiVec2{x + buttonWidth, desc.min.y + top + height},
                         .semantics = action.semantics,
                         .contentLayout = ProjectManagerButtonContentLayout::Centered,
                         .iconTone = action.iconTone,
                         .enabled = action.enabled,
                     });
        if (button.IsErr()) {
            return Result<ProjectManagerProjectToolbarResult>::Err(std::move(button).TakeError());
        }
        if (button.Unwrap()) {
            if (index == 0) {
                result.firstActionClicked = true;
            } else if (index == 1) {
                result.importProjectClicked = true;
            } else if (index == 2) {
                result.scanFolderClicked = true;
            }
        }
        x += buttonWidth + Scaled(context, 8.0F);
    }

    const float sortMinimumWidth = Scaled(context, 204.0F);
    const float sortNonLabelWidth = Scaled(context, 60.0F);
    const float searchWidth = Scaled(context, 334.0F);
    float maximumSortLabelWidth = 0.0F;
    for (const char* sortItem : sortItems) {
        maximumSortLabelWidth =
            std::max(maximumSortLabelWidth, TextSize(context.fonts.ui, sortItem).x);
    }
    auto sortWidthResult = ResolveProjectManagerTextButtonWidth(
        sortMinimumWidth, maximumSortLabelWidth, sortNonLabelWidth * 0.5F);
    if (sortWidthResult.IsErr()) {
        return Result<ProjectManagerProjectToolbarResult>::Err(
            std::move(sortWidthResult).TakeError());
    }
    const float sortWidth = sortWidthResult.Unwrap();
    const float right = desc.max.x - desc.outerMargin;
    const float filterTop = desc.responsiveClass == ui::ProjectManagerResponsiveClass::Wide
                                ? top
                                : Scaled(context, 70.0F);
    const dgui::DguiVec2 sortMin{right - sortWidth, desc.min.y + filterTop};
    const dgui::DguiVec2 sortMax{right, sortMin.y + height};
    const float sortLabelControlGap = Scaled(context, 12.0F);
    constexpr std::string_view kSortLabel = "Sort by:";
    const dgui::DguiVec2 sortLabelSize = TextSize(context.fonts.ui, kSortLabel);
    const float sortLabelX = sortMin.x - sortLabelControlGap - sortLabelSize.x;
    const dgui::DguiVec2 searchMax{sortLabelX - sortLabelControlGap, sortMax.y};
    const dgui::DguiVec2 searchMin{searchMax.x - searchWidth, sortMin.y};

    auto search = DrawProjectManagerSearchField(context, "pm.projects.search", "Search projects...",
                                                desc.searchBuffer, desc.searchBufferSize, searchMin,
                                                searchMax);
    if (search.IsErr()) {
        return Result<ProjectManagerProjectToolbarResult>::Err(std::move(search).TakeError());
    }

    DrawText(context.canvas, context.fonts.ui,
             dgui::DguiVec2{sortLabelX,
                            sortMin.y + (height - sortLabelSize.y) * 0.5F - Scaled(context, 1.0F)},
             context.colors.secondary, kSortLabel);

    auto sort = DrawProjectManagerSelect(context, "pm.projects.sort", sortItems, result.sortPreset,
                                         sortMin, sortMax);
    if (sort.IsErr()) {
        return Result<ProjectManagerProjectToolbarResult>::Err(std::move(sort).TakeError());
    }
    return Result<ProjectManagerProjectToolbarResult>::Ok(result);
}

auto DrawProjectManagerProjectDetail(const ProjectManagerCanvasContext& context,
                                     const ProjectManagerProjectDetailDesc& desc)
    -> Result<ProjectManagerProjectDetailResult> {
    ProjectManagerProjectDetailResult result{};
    if (desc.drawer) {
        context.canvas
            .AddRectFilled(desc.drawerMaskMin, desc.drawerMaskMax, context.colors.dimOverlay)
            .Unwrap();
        auto maskHit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
            .id = dgui::DguiId{.value = "pm.project_detail.drawer_mask"},
            .rect = dgui::DguiRect{.min = desc.drawerMaskMin, .max = desc.drawerMaskMax},
        });
        if (maskHit.IsErr()) {
            return Result<ProjectManagerProjectDetailResult>::Err(std::move(maskHit).TakeError());
        }
        if (maskHit.Unwrap().pressed) {
            result.closeDrawer = true;
            return Result<ProjectManagerProjectDetailResult>::Ok(result);
        }
    }

    context.canvas.AddRectFilled(desc.min, desc.max, context.colors.panel, Scaled(context, 5.0F))
        .Unwrap();
    context.canvas.AddRect(desc.min, desc.max, context.colors.border, Scaled(context, 5.0F))
        .Unwrap();
    if (desc.drawer) {
        const dgui::DguiVec2 closeMin{desc.max.x - Scaled(context, 44.0F),
                                      desc.min.y + Scaled(context, 12.0F)};
        const dgui::DguiVec2 closeMax{closeMin.x + Scaled(context, 28.0F),
                                      closeMin.y + Scaled(context, 28.0F)};
        auto closeHit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
            .id = dgui::DguiId{.value = "pm.project_detail.close_drawer"},
            .rect = dgui::DguiRect{.min = closeMin, .max = closeMax},
        });
        if (closeHit.IsErr()) {
            return Result<ProjectManagerProjectDetailResult>::Err(std::move(closeHit).TakeError());
        }
        if (closeHit.Unwrap().hovered) {
            context.canvas
                .AddRectFilled(closeMin, closeMax, context.colors.controlHover,
                               Scaled(context, 4.0F))
                .Unwrap();
        }
        auto closeIcon = DrawIcon(
            context, ui_theme::EditorIconRole::ChromeClose,
            dgui::DguiVec2{closeMin.x + Scaled(context, 4.0F), closeMin.y + Scaled(context, 4.0F)},
            dgui::DguiVec2{closeMax.x - Scaled(context, 4.0F), closeMax.y - Scaled(context, 4.0F)},
            closeHit.Unwrap().hovered ? context.colors.text : context.colors.secondary);
        if (closeIcon.IsErr()) {
            return Result<ProjectManagerProjectDetailResult>::Err(std::move(closeIcon).TakeError());
        }
        if (closeHit.Unwrap().pressed) {
            result.closeDrawer = true;
            return Result<ProjectManagerProjectDetailResult>::Ok(result);
        }
    }

    DrawClippedText(
        context.canvas, context.fonts.heading,
        dgui::DguiVec2{desc.min.x + Scaled(context, 20.0F), desc.min.y + Scaled(context, 20.0F)},
        context.colors.text, desc.name,
        dgui::DguiVec2{desc.min.x + Scaled(context, 20.0F), desc.min.y},
        dgui::DguiVec2{desc.max.x - Scaled(context, 20.0F), desc.max.y});
    DrawClippedText(
        context.canvas, context.fonts.ui,
        dgui::DguiVec2{desc.min.x + Scaled(context, 20.0F), desc.min.y + Scaled(context, 52.0F)},
        context.colors.secondary, desc.path,
        dgui::DguiVec2{desc.min.x + Scaled(context, 20.0F), desc.min.y},
        dgui::DguiVec2{desc.max.x - Scaled(context, 20.0F), desc.max.y});
    context.canvas
        .AddLine(dgui::DguiVec2{desc.min.x + Scaled(context, 20.0F),
                                desc.min.y + Scaled(context, 90.0F)},
                 dgui::DguiVec2{desc.max.x - Scaled(context, 20.0F),
                                desc.min.y + Scaled(context, 90.0F)},
                 context.colors.border, Scaled(context, 1.0F))
        .Unwrap();

    enum class ActionEffect : std::uint8_t {
        OpenProject,
        OpenProjectFolder,
        DuplicateProject,
        SaveTemplate,
        RenameProject,
        RemoveProject,
    };
    struct Action {
        const char* stableId;
        const char* label;
        ui_theme::EditorIconRole iconRole;
        editor_widgets::DuctActionSemantics semantics;
        ActionEffect effect;
    };
    constexpr Action kActions[] = {
        {"pm_visual_open",
         "Open Project",
         ui_theme::EditorIconRole::ProjectManagerPlay,
         {.role = editor_widgets::DuctActionRole::Primary},
         ActionEffect::OpenProject},
        {"pm_visual_folder",
         "Open Folder",
         ui_theme::EditorIconRole::ProjectManagerOpenFolder,
         {},
         ActionEffect::OpenProjectFolder},
        {"pm_visual_duplicate",
         "Duplicate",
         ui_theme::EditorIconRole::ProjectManagerDuplicate,
         {},
         ActionEffect::DuplicateProject},
        {"pm_visual_save_template",
         "Save as Template",
         ui_theme::EditorIconRole::ProjectManagerSaveAsTemplate,
         {},
         ActionEffect::SaveTemplate},
        {"pm_visual_rename",
         "Rename",
         ui_theme::EditorIconRole::ProjectManagerRename,
         {},
         ActionEffect::RenameProject},
        {"pm_visual_remove",
         "Remove from List",
         ui_theme::EditorIconRole::ProjectManagerRemove,
         {.effect = editor_widgets::DuctActionEffect::DestructiveEntry},
         ActionEffect::RemoveProject},
    };
    const auto actionEnabled = [&desc](ActionEffect effect) {
        switch (effect) {
        case ActionEffect::OpenProject:
            return desc.openProjectEnabled;
        case ActionEffect::OpenProjectFolder:
            return desc.openProjectFolderEnabled;
        case ActionEffect::DuplicateProject:
            return desc.duplicateProjectEnabled;
        case ActionEffect::SaveTemplate:
            return desc.saveTemplateEnabled;
        case ActionEffect::RenameProject:
            return desc.renameProjectEnabled;
        case ActionEffect::RemoveProject:
            return desc.removeProjectEnabled;
        }
        return false;
    };
    const float buttonGap = (desc.max.y - desc.min.y) < Scaled(context, 520.0F)
                                ? Scaled(context, 4.0F)
                                : Scaled(context, 10.0F);
    const float destructiveSectionGap = Scaled(context, 10.0F);
    const float actionBottomGap = Scaled(context, 22.0F);
    const float interButtonGaps = buttonGap * static_cast<float>(std::size(kActions) - 1U);
    const float height = std::clamp((desc.max.y - desc.min.y - Scaled(context, 110.0F) -
                                     interButtonGaps - destructiveSectionGap - actionBottomGap) /
                                        static_cast<float>(std::size(kActions)),
                                    Scaled(context, 28.0F), Scaled(context, 50.0F));
    float y = desc.min.y + Scaled(context, 110.0F);
    for (std::size_t actionIndex = 0; actionIndex < std::size(kActions); ++actionIndex) {
        const Action& action = kActions[actionIndex];
        if (actionIndex > 0) {
            y += buttonGap;
        }
        if (action.semantics.effect == editor_widgets::DuctActionEffect::DestructiveEntry) {
            y += destructiveSectionGap;
        }
        auto button = DrawProjectManagerActionButton(
            context, ProjectManagerActionButtonDesc{
                         .stableId = action.stableId,
                         .label = action.label,
                         .iconRole = action.iconRole,
                         .min = dgui::DguiVec2{desc.min.x + Scaled(context, 20.0F), y},
                         .max = dgui::DguiVec2{desc.max.x - Scaled(context, 20.0F), y + height},
                         .semantics = action.semantics,
                         .contentLayout = ProjectManagerButtonContentLayout::ActionColumns,
                         .enabled = actionEnabled(action.effect),
                     });
        if (button.IsErr()) {
            return Result<ProjectManagerProjectDetailResult>::Err(std::move(button).TakeError());
        }
        if (button.Unwrap()) {
            switch (action.effect) {
            case ActionEffect::OpenProject:
                result.openProjectClicked = true;
                break;
            case ActionEffect::OpenProjectFolder:
                result.openProjectFolderClicked = true;
                break;
            case ActionEffect::DuplicateProject:
                result.duplicateProjectClicked = true;
                break;
            case ActionEffect::SaveTemplate:
                result.saveTemplateClicked = true;
                break;
            case ActionEffect::RenameProject:
                result.renameProjectClicked = true;
                break;
            case ActionEffect::RemoveProject:
                result.removeProjectClicked = true;
                break;
            }
        }
        y += height;
    }

    const dgui::DguiVec2 metadataMin{desc.min.x + Scaled(context, 20.0F), y + actionBottomGap};
    const dgui::DguiVec2 metadataMax{
        desc.max.x - Scaled(context, 20.0F),
        std::min(desc.max.y - Scaled(context, 20.0F), y + Scaled(context, 195.0F))};
    if (metadataMax.y > metadataMin.y + Scaled(context, 40.0F)) {
        context.canvas
            .AddRectFilled(metadataMin, metadataMax, context.colors.metadata, Scaled(context, 2.0F))
            .Unwrap();
        context.canvas
            .AddRect(metadataMin, metadataMax, context.colors.border, Scaled(context, 2.0F))
            .Unwrap();
        constexpr std::array<const char*, 4> kLabels{"Engine Version", "Created", "Last Edited",
                                                     "Project Type"};
        const std::array<std::string_view, 4> kValues{desc.engineVersion, desc.created,
                                                      desc.lastEdited, desc.projectType};
        float rowY = metadataMin.y + Scaled(context, 18.0F);
        for (std::size_t index = 0; index < kLabels.size(); ++index) {
            DrawText(context.canvas, context.fonts.small,
                     dgui::DguiVec2{metadataMin.x + Scaled(context, 14.0F), rowY},
                     context.colors.secondary, kLabels[index]);
            const dgui::DguiVec2 valueSize = TextSize(context.fonts.small, kValues[index]);
            DrawText(context.canvas, context.fonts.small,
                     dgui::DguiVec2{metadataMax.x - Scaled(context, 14.0F) - valueSize.x, rowY},
                     context.colors.secondary, kValues[index]);
            rowY += Scaled(context, 34.0F);
        }
    }
    return Result<ProjectManagerProjectDetailResult>::Ok(result);
}

} // namespace duct::editor
