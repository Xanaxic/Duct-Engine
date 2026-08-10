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

auto DrawProjectManagerNavigation(const ProjectManagerCanvasContext& context,
                                  const ProjectManagerNavigationDesc& desc)
    -> Result<ProjectManagerNavigationResult> {
    if (desc.tabs.empty()) {
        return Result<ProjectManagerNavigationResult>::Err(
            ErrorCode::InvalidData, "ProjectManager surface navigation requires tabs",
            duct::ErrorSubsystem::Editor);
    }

    ProjectManagerNavigationResult result{.activeTab = desc.activeTab};
    context.canvas.AddRectFilled(desc.min, desc.max, context.colors.navigation).Unwrap();
    context.canvas
        .AddLine(dgui::DguiVec2{desc.min.x, desc.max.y - Scaled(context, 1.0F)}, desc.max,
                 context.colors.navigationShadow, Scaled(context, 1.0F))
        .Unwrap();

    float x = desc.min.x;
    for (const ProjectManagerNavigationTabDesc& tab : desc.tabs) {
        if (tab.width <= 0.0F) {
            return Result<ProjectManagerNavigationResult>::Err(
                ErrorCode::InvalidData, "ProjectManager surface navigation tab width is invalid",
                duct::ErrorSubsystem::Editor);
        }
        const dgui::DguiVec2 tabMin{x, desc.min.y};
        const dgui::DguiVec2 tabMax{x + tab.width, desc.max.y};
        auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
            .id = dgui::DguiId{.value = tab.stableId},
            .rect = dgui::DguiRect{.min = tabMin, .max = tabMax},
        });
        if (hit.IsErr()) {
            return Result<ProjectManagerNavigationResult>::Err(std::move(hit).TakeError());
        }
        if (hit.Unwrap().pressed) {
            result.activeTab = tab.index;
        }
        const bool hovered = hit.Unwrap().hovered;
        const bool selected = result.activeTab == tab.index;
        if (selected || hovered) {
            context.canvas
                .AddRectFilled(tabMin, tabMax,
                               selected ? context.colors.cardHover : context.colors.tabInactive)
                .Unwrap();
        }
        if (selected) {
            context.canvas
                .AddRectFilled(dgui::DguiVec2{tabMin.x, tabMax.y - Scaled(context, 2.0F)}, tabMax,
                               context.colors.accent)
                .Unwrap();
        }
        const dgui::DguiVec2 size = TextSize(context.fonts.ui, tab.label);
        DrawText(context.canvas, context.fonts.ui,
                 dgui::DguiVec2{tabMin.x + (tab.width - size.x) * 0.5F,
                                tabMin.y + (tabMax.y - tabMin.y - size.y) * 0.5F -
                                    Scaled(context, 1.0F)},
                 selected ? context.colors.accent : context.colors.secondary, tab.label);
        x += tab.width;
    }

    const float settingsWidth = Scaled(context, 142.0F);
    const dgui::DguiVec2 settingsMin{desc.max.x - desc.outerMargin - settingsWidth, desc.min.y};
    const dgui::DguiVec2 settingsMax{settingsMin.x + settingsWidth, desc.max.y};
    auto settings = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .id = dgui::DguiId{.value = "pm_visual_settings"},
        .rect = dgui::DguiRect{.min = settingsMin, .max = settingsMax},
    });
    if (settings.IsErr()) {
        return Result<ProjectManagerNavigationResult>::Err(std::move(settings).TakeError());
    }
    result.settingsClicked = settings.Unwrap().pressed;
    const bool settingsHovered = settings.Unwrap().hovered;
    if (settingsHovered) {
        context.canvas.AddRectFilled(settingsMin, settingsMax, context.colors.settingsButton)
            .Unwrap();
    }

    const float settingsIconSize = Scaled(context, 24.0F);
    const float settingsIconTextGap = Scaled(context, 10.0F);
    constexpr std::string_view kSettingsLabel = "Settings";
    const dgui::DguiVec2 settingsLabelSize = TextSize(context.fonts.ui, kSettingsLabel);
    auto horizontal = ResolveProjectManagerCenteredContentLayout(
        settingsWidth, settingsIconSize, settingsIconTextGap, settingsLabelSize.x);
    auto vertical = ResolveProjectManagerButtonVerticalLayout(
        settingsMax.y - settingsMin.y, settingsIconSize, settingsLabelSize.y);
    if (horizontal.IsErr() || vertical.IsErr()) {
        return Result<ProjectManagerNavigationResult>::Err(
            ErrorCode::InvalidData, "ProjectManager surface navigation settings content is invalid",
            duct::ErrorSubsystem::Editor);
    }
    const dgui::DguiVec2 iconMin{settingsMin.x + horizontal.Unwrap().iconX,
                                 settingsMin.y + vertical.Unwrap().iconY};
    auto icon = DrawIcon(context, ui_theme::EditorIconRole::ProjectManagerSettings, iconMin,
                         dgui::DguiVec2{iconMin.x + settingsIconSize, iconMin.y + settingsIconSize},
                         settingsHovered ? context.colors.text : context.colors.secondary);
    if (icon.IsErr()) {
        return Result<ProjectManagerNavigationResult>::Err(std::move(icon).TakeError());
    }
    DrawText(context.canvas, context.fonts.ui,
             dgui::DguiVec2{settingsMin.x + horizontal.Unwrap().textX,
                            settingsMin.y + vertical.Unwrap().textY},
             settingsHovered ? context.colors.text : context.colors.secondary, kSettingsLabel);
    return Result<ProjectManagerNavigationResult>::Ok(result);
}

auto DrawProjectManagerStatusBar(const ProjectManagerCanvasContext& context,
                                 const ProjectManagerStatusBarDesc& desc)
    -> Result<ProjectManagerStatusBarResult> {
    ProjectManagerStatusBarResult result{};
    context.canvas.AddRectFilled(desc.min, desc.max, context.colors.statusBar).Unwrap();
    context.canvas.AddLine(desc.min, dgui::DguiVec2{desc.max.x, desc.min.y}, context.colors.border)
        .Unwrap();
    if (desc.activeTab == 1) {
        const dgui::DguiVec2 engineSize = TextSize(context.fonts.small, desc.engineText);
        DrawText(context.canvas, context.fonts.small,
                 dgui::DguiVec2{desc.min.x + desc.outerMargin,
                                desc.min.y + (desc.max.y - desc.min.y - engineSize.y) * 0.5F -
                                    Scaled(context, 1.0F)},
                 context.colors.secondary, desc.engineText);
        const dgui::DguiVec2 countSize = TextSize(context.fonts.small, desc.templateCountText);
        DrawText(context.canvas, context.fonts.small,
                 dgui::DguiVec2{desc.max.x - desc.outerMargin - countSize.x,
                                desc.min.y + (desc.max.y - desc.min.y - countSize.y) * 0.5F -
                                    Scaled(context, 1.0F)},
                 context.colors.secondary, desc.templateCountText);
        return Result<ProjectManagerStatusBarResult>::Ok(result);
    }

    const std::array<std::string_view, 3> statuses{
        desc.engineText,
        desc.projectCountText,
        desc.lastScanText,
    };
    float x = desc.min.x + Scaled(context, 24.0F);
    const std::size_t statusCount =
        desc.responsiveClass == ui::ProjectManagerResponsiveClass::Wide
            ? statuses.size()
            : (desc.responsiveClass == ui::ProjectManagerResponsiveClass::Compact ? 2U : 1U);
    for (std::size_t index = 0; index < statusCount; ++index) {
        const dgui::DguiVec2 size = TextSize(context.fonts.small, statuses[index]);
        DrawText(context.canvas, context.fonts.small,
                 dgui::DguiVec2{x, desc.min.y + (desc.max.y - desc.min.y - size.y) * 0.5F -
                                       Scaled(context, 1.0F)},
                 context.colors.secondary, statuses[index]);
        x += size.x + Scaled(context, 18.0F);
        if (index + 1 < statusCount) {
            context.canvas
                .AddLine(dgui::DguiVec2{x, desc.min.y + Scaled(context, 14.0F)},
                         dgui::DguiVec2{x, desc.max.y - Scaled(context, 14.0F)},
                         context.colors.border, Scaled(context, 1.0F))
                .Unwrap();
            x += Scaled(context, 18.0F);
        }
    }

    const dgui::DguiVec2 updateSize = TextSize(context.fonts.ui, desc.updateActionLabel);
    const float iconSize = Scaled(context, 24.0F);
    const float groupWidth = iconSize + Scaled(context, 10.0F) + updateSize.x;
    const dgui::DguiVec2 hitMin{desc.max.x - desc.outerMargin - groupWidth, desc.min.y};
    auto updateHit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .id = dgui::DguiId{.value = "pm.status.update"},
        .rect =
            dgui::DguiRect{
                .min = hitMin,
                .max = dgui::DguiVec2{hitMin.x + groupWidth, desc.max.y},
            },
        .disabled = !desc.updateActionEnabled,
    });
    if (updateHit.IsErr()) {
        return Result<ProjectManagerStatusBarResult>::Err(std::move(updateHit).TakeError());
    }
    result.updateClicked = updateHit.Unwrap().pressed;
    const bool hovered = updateHit.Unwrap().hovered;
    const dgui::DguiColor foreground =
        !desc.updateActionEnabled ? context.colors.muted
                                  : (hovered ? context.colors.text : context.colors.secondary);
    const dgui::DguiVec2 iconMin{hitMin.x,
                                 desc.min.y + (desc.max.y - desc.min.y - iconSize) * 0.5F};
    auto icon = DrawIcon(context, ui_theme::EditorIconRole::ProjectManagerUpdate, iconMin,
                         dgui::DguiVec2{iconMin.x + iconSize, iconMin.y + iconSize}, foreground);
    if (icon.IsErr()) {
        return Result<ProjectManagerStatusBarResult>::Err(std::move(icon).TakeError());
    }
    DrawText(context.canvas, context.fonts.ui,
             dgui::DguiVec2{iconMin.x + iconSize + Scaled(context, 10.0F),
                            desc.min.y + (desc.max.y - desc.min.y - updateSize.y) * 0.5F -
                                Scaled(context, 1.0F)},
             foreground, desc.updateActionLabel);
    return Result<ProjectManagerStatusBarResult>::Ok(result);
}

} // namespace duct::editor
