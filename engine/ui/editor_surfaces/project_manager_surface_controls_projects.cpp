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
                       5.0F)
        .Unwrap();
    context.canvas
        .AddRect(desc.min, desc.max, desc.selected ? context.colors.accent : context.colors.border,
                 5.0F, desc.selected ? 1.5F : 1.0F)
        .Unwrap();

    constexpr float kStarSize = 26.0F;
    const dgui::DguiVec2 starMin{desc.min.x + 16.0F,
                                 desc.min.y + (desc.max.y - desc.min.y - kStarSize) * 0.5F};
    auto star = DrawIcon(context,
                         desc.favorite ? ui_theme::EditorIconRole::ProjectManagerFavoriteFilled
                                       : ui_theme::EditorIconRole::ProjectManagerFavoriteOutline,
                         starMin, dgui::DguiVec2{starMin.x + kStarSize, starMin.y + kStarSize},
                         desc.favorite ? context.colors.accent : context.colors.muted);
    if (star.IsErr()) {
        return Result<ProjectManagerProjectRowResult>::Err(std::move(star).TakeError());
    }

    const dgui::DguiVec2 thumbMin{
        desc.min.x + 64.0F, desc.min.y + (desc.max.y - desc.min.y - desc.thumbnailSize) * 0.5F};
    const dgui::DguiVec2 thumbMax{thumbMin.x + desc.thumbnailSize, thumbMin.y + desc.thumbnailSize};
    context.canvas.AddRectFilled(thumbMin, thumbMax, context.colors.thumbnail, 4.0F).Unwrap();
    context.canvas.AddRect(thumbMin, thumbMax, context.colors.border, 4.0F).Unwrap();
    if (desc.missingPath) {
        const dgui::DguiVec2 folderMin{thumbMin.x + 38.0F, thumbMin.y + 38.0F};
        auto folder = DrawIcon(context, ui_theme::EditorIconRole::ProjectManagerOpenFolder,
                               folderMin, dgui::DguiVec2{folderMin.x + 36.0F, folderMin.y + 36.0F},
                               context.colors.muted);
        if (folder.IsErr()) {
            return Result<ProjectManagerProjectRowResult>::Err(std::move(folder).TakeError());
        }
        auto warning =
            DrawIcon(context, ui_theme::EditorIconRole::ProjectManagerMissingPath,
                     dgui::DguiVec2{thumbMax.x - 28.0F, thumbMax.y - 28.0F},
                     dgui::DguiVec2{thumbMax.x - 4.0F, thumbMax.y - 4.0F}, context.colors.error);
        if (warning.IsErr()) {
            return Result<ProjectManagerProjectRowResult>::Err(std::move(warning).TakeError());
        }
    }

    const float textLeft = thumbMax.x + 24.0F;
    const float textRight = desc.max.x - 18.0F;
    const bool wide = desc.responsiveClass == ui::ProjectManagerResponsiveClass::Wide;
    DrawClippedText(context.canvas, context.fonts.heading,
                    dgui::DguiVec2{textLeft, desc.min.y + (wide ? 27.0F : 20.0F)},
                    context.colors.text, desc.name, dgui::DguiVec2{textLeft, desc.min.y},
                    dgui::DguiVec2{textRight, desc.max.y});
    DrawClippedText(context.canvas, context.fonts.ui,
                    dgui::DguiVec2{textLeft, desc.min.y + (wide ? 61.0F : 52.0F)},
                    context.colors.secondary, desc.path, dgui::DguiVec2{textLeft, desc.min.y},
                    dgui::DguiVec2{textRight, desc.max.y});
    if (desc.showLowPriorityMeta) {
        DrawClippedText(context.canvas, context.fonts.small,
                        dgui::DguiVec2{textLeft, desc.min.y + 104.0F}, context.colors.muted,
                        desc.meta, dgui::DguiVec2{textLeft, desc.min.y},
                        dgui::DguiVec2{textRight, desc.max.y});
    }

    if (!desc.tags.empty()) {
        float totalWidth = 0.0F;
        for (std::size_t i = 0; i < desc.tags.size(); ++i) {
            totalWidth += ProjectManagerBadgeWidth(context, desc.tags[i].label);
            if (i + 1 < desc.tags.size()) {
                totalWidth += 8.0F;
            }
        }
        float tagX = desc.max.x - 18.0F - totalWidth;
        for (const ProjectManagerTagDesc& tag : desc.tags) {
            DrawProjectManagerBadge(context, tag.label, tag.tone,
                                    dgui::DguiVec2{tagX, desc.min.y + (wide ? 76.0F : 68.0F)});
            tagX += ProjectManagerBadgeWidth(context, tag.label) + 8.0F;
        }
    } else if (!desc.status.empty()) {
        const float width = ProjectManagerBadgeWidth(context, desc.status);
        DrawProjectManagerBadge(
            context, desc.status, desc.statusTone,
            dgui::DguiVec2{desc.max.x - 18.0F - width, desc.min.y + (wide ? 76.0F : 68.0F)});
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

    constexpr float kTop = 14.0F;
    constexpr float kHeight = 48.0F;
    float x = desc.min.x + desc.outerMargin;
    for (std::size_t index = 0; index < desc.actions.size(); ++index) {
        const ProjectManagerToolbarActionDesc& action = desc.actions[index];
        const float contentWidth = kProjectManagerButtonIconSize +
                                   kProjectManagerButtonIconTextGap +
                                   TextSize(context.fonts.ui, action.label).x;
        const float buttonWidth = std::max(
            action.width, contentWidth + kProjectManagerToolbarActionHorizontalPadding * 2.0F);
        auto button = DrawProjectManagerButton(
            context, ProjectManagerButtonDesc{
                         .stableId = action.stableId,
                         .label = action.label,
                         .iconRole = action.iconRole,
                         .min = dgui::DguiVec2{x, desc.min.y + kTop},
                         .max = dgui::DguiVec2{x + buttonWidth, desc.min.y + kTop + kHeight},
                         .tone = ProjectManagerButtonTone::Secondary,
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
        x += buttonWidth + 8.0F;
    }

    constexpr float kSortMinimumWidth = 204.0F;
    constexpr float kSortNonLabelWidth = 60.0F;
    constexpr float kSearchWidth = 334.0F;
    float maximumSortLabelWidth = 0.0F;
    for (const char* sortItem : sortItems) {
        maximumSortLabelWidth =
            std::max(maximumSortLabelWidth, TextSize(context.fonts.ui, sortItem).x);
    }
    auto sortWidthResult = ResolveProjectManagerTextButtonWidth(
        kSortMinimumWidth, maximumSortLabelWidth, kSortNonLabelWidth * 0.5F);
    if (sortWidthResult.IsErr()) {
        return Result<ProjectManagerProjectToolbarResult>::Err(
            std::move(sortWidthResult).TakeError());
    }
    const float sortWidth = sortWidthResult.Unwrap();
    const float right = desc.max.x - desc.outerMargin;
    const float filterTop =
        desc.responsiveClass == ui::ProjectManagerResponsiveClass::Wide ? kTop : 70.0F;
    const dgui::DguiVec2 sortMin{right - sortWidth, desc.min.y + filterTop};
    const dgui::DguiVec2 sortMax{right, sortMin.y + kHeight};
    constexpr float kSortLabelControlGap = 12.0F;
    constexpr std::string_view kSortLabel = "Sort by:";
    const dgui::DguiVec2 sortLabelSize = TextSize(context.fonts.ui, kSortLabel);
    const float sortLabelX = sortMin.x - kSortLabelControlGap - sortLabelSize.x;
    const dgui::DguiVec2 searchMax{sortLabelX - kSortLabelControlGap, sortMax.y};
    const dgui::DguiVec2 searchMin{searchMax.x - kSearchWidth, sortMin.y};

    auto search = DrawProjectManagerSearchField(context, "pm.projects.search", "Search projects...",
                                                desc.searchBuffer, desc.searchBufferSize, searchMin,
                                                searchMax);
    if (search.IsErr()) {
        return Result<ProjectManagerProjectToolbarResult>::Err(std::move(search).TakeError());
    }

    DrawText(context.canvas, context.fonts.ui,
             dgui::DguiVec2{sortLabelX, sortMin.y + (kHeight - sortLabelSize.y) * 0.5F - 1.0F},
             context.colors.secondary, kSortLabel);

    auto sort = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .id = dgui::DguiId{.value = "pm_visual_sort"},
        .rect = dgui::DguiRect{.min = sortMin, .max = sortMax},
    });
    if (sort.IsErr()) {
        return Result<ProjectManagerProjectToolbarResult>::Err(std::move(sort).TakeError());
    }
    if (sort.Unwrap().pressed) {
        auto opened = dgui::OpenPopup(*context.dgui, "pm_visual_sort_popup");
        if (opened.IsErr()) {
            return Result<ProjectManagerProjectToolbarResult>::Err(std::move(opened).TakeError());
        }
    }
    const bool sortHovered = sort.Unwrap().hovered;
    context.canvas
        .AddRectFilled(sortMin, sortMax,
                       sortHovered ? context.colors.controlHover : context.colors.control, 4.0F)
        .Unwrap();
    context.canvas.AddRect(sortMin, sortMax, context.colors.border, 4.0F).Unwrap();
    DrawClippedText(
        context.canvas, context.fonts.ui, dgui::DguiVec2{sortMin.x + 16.0F, sortMin.y + 14.0F},
        context.colors.text, sortItems[static_cast<std::size_t>(result.sortPreset)],
        dgui::DguiVec2{sortMin.x + 16.0F, sortMin.y}, dgui::DguiVec2{sortMax.x - 42.0F, sortMax.y});
    auto chevron =
        DrawIcon(context, ui_theme::EditorIconRole::ProjectManagerSortChevron,
                 dgui::DguiVec2{sortMax.x - 32.0F, sortMin.y + 13.0F},
                 dgui::DguiVec2{sortMax.x - 10.0F, sortMin.y + 35.0F}, context.colors.secondary);
    if (chevron.IsErr()) {
        return Result<ProjectManagerProjectToolbarResult>::Err(std::move(chevron).TakeError());
    }

    auto popupPlacement =
        dgui::SetNextWindowPosition(*context.dgui, dgui::DguiVec2{sortMin.x, sortMax.y + 4.0F});
    if (popupPlacement.IsErr()) {
        return Result<ProjectManagerProjectToolbarResult>::Err(
            std::move(popupPlacement).TakeError());
    }
    auto popupSize = dgui::SetNextWindowSize(*context.dgui, dgui::DguiVec2{sortWidth, 0.0F});
    if (popupSize.IsErr()) {
        return Result<ProjectManagerProjectToolbarResult>::Err(std::move(popupSize).TakeError());
    }
    auto popupStyleResult =
        dgui::DguiStyleScope::Begin(*context.dgui, dgui::DguiStyleScopeDesc{
                                                       .preset = dgui::DguiStylePreset::Popup,
                                                       .padding = dgui::DguiVec2{6.0F, 6.0F},
                                                       .firstColor = context.colors.scrollbarTrack,
                                                       .secondColor = context.colors.popupBorder,
                                                   });
    if (popupStyleResult.IsErr()) {
        return Result<ProjectManagerProjectToolbarResult>::Err(
            std::move(popupStyleResult).TakeError());
    }
    auto popupStyle = std::move(popupStyleResult).Unwrap();
    auto popupScopeResult = dgui::DguiPopupScope::Begin(
        *context.dgui, dgui::DguiPopupDesc{.stableId = "pm_visual_sort_popup"});
    if (popupScopeResult.IsErr()) {
        return Result<ProjectManagerProjectToolbarResult>::Err(
            std::move(popupScopeResult).TakeError());
    }
    auto popupScope = std::move(popupScopeResult).Unwrap();
    if (popupScope.IsVisible()) {
        for (int index = 0; index < static_cast<int>(sortItems.size()); ++index) {
            auto option = dgui::SelectOption(
                *context.dgui, dgui::DguiSelectOptionDesc{
                                   .id = dgui::DguiId{.value = std::string("pm.projects.sort.") +
                                                               std::to_string(index)},
                                   .label = sortItems[static_cast<std::size_t>(index)],
                                   .selected = result.sortPreset == index,
                               });
            if (option.IsErr()) {
                return Result<ProjectManagerProjectToolbarResult>::Err(
                    std::move(option).TakeError());
            }
            if (option.Unwrap().interaction.pressed) {
                result.sortPreset = index;
            }
        }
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

    context.canvas.AddRectFilled(desc.min, desc.max, context.colors.panel, 5.0F).Unwrap();
    context.canvas.AddRect(desc.min, desc.max, context.colors.border, 5.0F).Unwrap();
    if (desc.drawer) {
        const dgui::DguiVec2 closeMin{desc.max.x - 44.0F, desc.min.y + 12.0F};
        const dgui::DguiVec2 closeMax{closeMin.x + 28.0F, closeMin.y + 28.0F};
        auto closeHit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
            .id = dgui::DguiId{.value = "pm.project_detail.close_drawer"},
            .rect = dgui::DguiRect{.min = closeMin, .max = closeMax},
        });
        if (closeHit.IsErr()) {
            return Result<ProjectManagerProjectDetailResult>::Err(std::move(closeHit).TakeError());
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
            return Result<ProjectManagerProjectDetailResult>::Err(std::move(closeIcon).TakeError());
        }
        if (closeHit.Unwrap().pressed) {
            result.closeDrawer = true;
            return Result<ProjectManagerProjectDetailResult>::Ok(result);
        }
    }

    DrawClippedText(context.canvas, context.fonts.heading,
                    dgui::DguiVec2{desc.min.x + 20.0F, desc.min.y + 20.0F}, context.colors.text,
                    desc.name, dgui::DguiVec2{desc.min.x + 20.0F, desc.min.y},
                    dgui::DguiVec2{desc.max.x - 20.0F, desc.max.y});
    DrawClippedText(
        context.canvas, context.fonts.ui, dgui::DguiVec2{desc.min.x + 20.0F, desc.min.y + 52.0F},
        context.colors.secondary, desc.path, dgui::DguiVec2{desc.min.x + 20.0F, desc.min.y},
        dgui::DguiVec2{desc.max.x - 20.0F, desc.max.y});
    context.canvas
        .AddLine(dgui::DguiVec2{desc.min.x + 20.0F, desc.min.y + 90.0F},
                 dgui::DguiVec2{desc.max.x - 20.0F, desc.min.y + 90.0F}, context.colors.border)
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
        ProjectManagerButtonTone tone;
        ActionEffect effect;
    };
    constexpr Action kActions[] = {
        {"pm_visual_open", "Open Project", ui_theme::EditorIconRole::ProjectManagerPlay,
         ProjectManagerButtonTone::Primary, ActionEffect::OpenProject},
        {"pm_visual_folder", "Open Folder", ui_theme::EditorIconRole::ProjectManagerOpenFolder,
         ProjectManagerButtonTone::Secondary, ActionEffect::OpenProjectFolder},
        {"pm_visual_duplicate", "Duplicate", ui_theme::EditorIconRole::ProjectManagerDuplicate,
         ProjectManagerButtonTone::Secondary, ActionEffect::DuplicateProject},
        {"pm_visual_save_template", "Save as Template",
         ui_theme::EditorIconRole::ProjectManagerSaveAsTemplate,
         ProjectManagerButtonTone::Secondary, ActionEffect::SaveTemplate},
        {"pm_visual_rename", "Rename", ui_theme::EditorIconRole::ProjectManagerRename,
         ProjectManagerButtonTone::Secondary, ActionEffect::RenameProject},
        {"pm_visual_remove", "Remove from List", ui_theme::EditorIconRole::ProjectManagerRemove,
         ProjectManagerButtonTone::Danger, ActionEffect::RemoveProject},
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
    const float buttonGap = (desc.max.y - desc.min.y) < 520.0F ? 4.0F : 10.0F;
    constexpr float kDestructiveSectionGap = 10.0F;
    constexpr float kActionBottomGap = 22.0F;
    const float interButtonGaps = buttonGap * static_cast<float>(std::size(kActions) - 1U);
    const float height = std::clamp((desc.max.y - desc.min.y - 110.0F - interButtonGaps -
                                     kDestructiveSectionGap - kActionBottomGap) /
                                        static_cast<float>(std::size(kActions)),
                                    28.0F, 50.0F);
    float y = desc.min.y + 110.0F;
    for (std::size_t actionIndex = 0; actionIndex < std::size(kActions); ++actionIndex) {
        const Action& action = kActions[actionIndex];
        if (actionIndex > 0) {
            y += buttonGap;
        }
        if (action.tone == ProjectManagerButtonTone::Danger) {
            y += kDestructiveSectionGap;
        }
        auto button = DrawProjectManagerButton(
            context, ProjectManagerButtonDesc{
                         .stableId = action.stableId,
                         .label = action.label,
                         .iconRole = action.iconRole,
                         .min = dgui::DguiVec2{desc.min.x + 20.0F, y},
                         .max = dgui::DguiVec2{desc.max.x - 20.0F, y + height},
                         .tone = action.tone,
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

    const dgui::DguiVec2 metadataMin{desc.min.x + 20.0F, y + kActionBottomGap};
    const dgui::DguiVec2 metadataMax{desc.max.x - 20.0F, std::min(desc.max.y - 20.0F, y + 195.0F)};
    if (metadataMax.y > metadataMin.y + 40.0F) {
        context.canvas.AddRectFilled(metadataMin, metadataMax, context.colors.metadata, 2.0F)
            .Unwrap();
        context.canvas.AddRect(metadataMin, metadataMax, context.colors.border, 2.0F).Unwrap();
        constexpr std::array<const char*, 4> kLabels{"Engine Version", "Created", "Last Edited",
                                                     "Project Type"};
        const std::array<std::string_view, 4> kValues{desc.engineVersion, desc.created,
                                                      desc.lastEdited, desc.projectType};
        float rowY = metadataMin.y + 18.0F;
        for (std::size_t index = 0; index < kLabels.size(); ++index) {
            DrawText(context.canvas, context.fonts.small,
                     dgui::DguiVec2{metadataMin.x + 14.0F, rowY}, context.colors.secondary,
                     kLabels[index]);
            const dgui::DguiVec2 valueSize = TextSize(context.fonts.small, kValues[index]);
            DrawText(context.canvas, context.fonts.small,
                     dgui::DguiVec2{metadataMax.x - 14.0F - valueSize.x, rowY},
                     context.colors.secondary, kValues[index]);
            rowY += 34.0F;
        }
    }
    return Result<ProjectManagerProjectDetailResult>::Ok(result);
}

} // namespace duct::editor
