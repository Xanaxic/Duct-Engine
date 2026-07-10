#include "editor-app/app/manager/project_manager_visual_preview_layout.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace duct::editor {

namespace {

constexpr float kMinimumWidth = 760.0F;
constexpr float kMinimumHeight = 560.0F;
constexpr float kNavigationHeight = 52.0F;
constexpr float kStatusHeight = 52.0F;
constexpr float kBodyBottomGap = 20.0F;
constexpr float kPanelGap = 12.0F;
constexpr float kProjectRowGap = 8.0F;
constexpr float kMinimumActionButtonWidth = 160.0F;
constexpr float kActionIconColumnRatio = 0.28F;
constexpr float kActionTextColumnOffset = 30.0F;
constexpr float kTemplateToolbarTop = 14.0F;
constexpr float kTemplateToolbarSecondRowTop = 70.0F;
constexpr float kTemplateToolbarControlHeight = 48.0F;
constexpr float kTemplateToolbarControlGap = 8.0F;
constexpr float kTemplateAllFilterWidth = 72.0F;
constexpr float kTemplateBuiltInFilterWidth = 112.0F;
constexpr float kTemplateCustomFilterWidth = 104.0F;
constexpr float kTemplateWideSearchWidth = 334.0F;
constexpr float kTemplateCompactSearchWidth = 320.0F;

} // namespace

auto ResolveProjectManagerVisualPreviewLayout(float width, float height)
    -> Result<ProjectManagerVisualPreviewLayout> {
    if (!std::isfinite(width) || !std::isfinite(height) || width < kMinimumWidth ||
        height < kMinimumHeight) {
        return Result<ProjectManagerVisualPreviewLayout>::Err(
            ErrorCode::InvalidData,
            "ProjectManager visual preview canvas cannot preserve the reference layout");
    }

    auto responsive = ui::ResolveProjectManagerResponsiveLayout(width);
    if (responsive.IsErr()) {
        return Result<ProjectManagerVisualPreviewLayout>::Err(responsive.GetError(),
                                                              std::string(responsive.GetMessage()));
    }
    const auto responsiveMetrics = responsive.Unwrap();
    const auto responsiveClass = responsiveMetrics.layoutClass;
    const bool wide = responsiveClass == ui::ProjectManagerResponsiveClass::Wide;
    const bool narrow = responsiveClass == ui::ProjectManagerResponsiveClass::Narrow;
    const float toolbarHeight = wide ? 76.0F : 124.0F;
    const float outerMargin = wide ? 24.0F : 16.0F;
    const float projectRowHeight = responsiveMetrics.projectRowHeight;
    const float thumbnailSize = responsiveMetrics.thumbnailSize;

    const float bodyY = kNavigationHeight + toolbarHeight;
    const float bodyHeight = height - bodyY - kStatusHeight - kBodyBottomGap;
    const float detailWidth =
        narrow ? responsiveMetrics.detailWidth
               : (wide ? std::clamp((width - outerMargin * 2.0F) * 0.25F, 300.0F, 360.0F) : 300.0F);
    const float listWidth =
        narrow ? width - outerMargin * 2.0F : width - outerMargin * 2.0F - kPanelGap - detailWidth;
    if (bodyHeight <= 0.0F || listWidth <= 0.0F) {
        return Result<ProjectManagerVisualPreviewLayout>::Err(
            ErrorCode::InvalidData,
            "ProjectManager visual preview canvas resolved an invalid body region");
    }

    return Result<ProjectManagerVisualPreviewLayout>::Ok(ProjectManagerVisualPreviewLayout{
        .responsiveClass = responsiveClass,
        .navigation =
            ProjectManagerVisualRect{
                .x = 0.0F,
                .y = 0.0F,
                .width = width,
                .height = kNavigationHeight,
            },
        .toolbar =
            ProjectManagerVisualRect{
                .x = 0.0F,
                .y = kNavigationHeight,
                .width = width,
                .height = toolbarHeight,
            },
        .projectList =
            ProjectManagerVisualRect{
                .x = outerMargin,
                .y = bodyY,
                .width = listWidth,
                .height = bodyHeight,
            },
        .detailPanel =
            ProjectManagerVisualRect{
                .x = narrow ? width - detailWidth : outerMargin + listWidth + kPanelGap,
                .y = bodyY,
                .width = detailWidth,
                .height = bodyHeight,
            },
        .statusBar =
            ProjectManagerVisualRect{
                .x = 0.0F,
                .y = height - kStatusHeight,
                .width = width,
                .height = kStatusHeight,
            },
        .outerMargin = outerMargin,
        .panelGap = kPanelGap,
        .projectRowHeight = projectRowHeight,
        .projectRowGap = kProjectRowGap,
        .thumbnailSize = thumbnailSize,
        .detailIsDrawer = narrow,
        .showLowPriorityMeta = responsiveMetrics.showLowPriorityMeta,
    });
}

auto ResolveProjectManagerTemplateToolbarLayout(float width,
                                                ui::ProjectManagerResponsiveClass responsiveClass)
    -> Result<ProjectManagerTemplateToolbarLayout> {
    if (!std::isfinite(width) || width < kMinimumWidth) {
        return Result<ProjectManagerTemplateToolbarLayout>::Err(
            ErrorCode::InvalidData,
            "ProjectManager template toolbar cannot preserve the minimum canvas width");
    }

    const bool wide = responsiveClass == ui::ProjectManagerResponsiveClass::Wide;
    const bool narrow = responsiveClass == ui::ProjectManagerResponsiveClass::Narrow;
    const float outerMargin = wide ? 24.0F : 16.0F;
    const float searchWidth = narrow
                                  ? width - outerMargin * 2.0F
                                  : (wide ? kTemplateWideSearchWidth : kTemplateCompactSearchWidth);
    const float searchTop = wide ? kTemplateToolbarTop : kTemplateToolbarSecondRowTop;
    const float builtInX = outerMargin + kTemplateAllFilterWidth + kTemplateToolbarControlGap;
    const float customX = builtInX + kTemplateBuiltInFilterWidth + kTemplateToolbarControlGap;

    return Result<ProjectManagerTemplateToolbarLayout>::Ok(ProjectManagerTemplateToolbarLayout{
        .allFilter =
            ProjectManagerVisualRect{
                .x = outerMargin,
                .y = kTemplateToolbarTop,
                .width = kTemplateAllFilterWidth,
                .height = kTemplateToolbarControlHeight,
            },
        .builtInFilter =
            ProjectManagerVisualRect{
                .x = builtInX,
                .y = kTemplateToolbarTop,
                .width = kTemplateBuiltInFilterWidth,
                .height = kTemplateToolbarControlHeight,
            },
        .customFilter =
            ProjectManagerVisualRect{
                .x = customX,
                .y = kTemplateToolbarTop,
                .width = kTemplateCustomFilterWidth,
                .height = kTemplateToolbarControlHeight,
            },
        .search =
            ProjectManagerVisualRect{
                .x = width - outerMargin - searchWidth,
                .y = searchTop,
                .width = searchWidth,
                .height = kTemplateToolbarControlHeight,
            },
    });
}

auto ResolveProjectManagerVisualActionContentLayout(float buttonWidth)
    -> Result<ProjectManagerVisualActionContentLayout> {
    if (!std::isfinite(buttonWidth) || buttonWidth < kMinimumActionButtonWidth) {
        return Result<ProjectManagerVisualActionContentLayout>::Err(
            ErrorCode::InvalidData,
            "ProjectManager visual preview action button cannot preserve aligned content columns");
    }

    const float iconX = buttonWidth * kActionIconColumnRatio;
    return Result<ProjectManagerVisualActionContentLayout>::Ok(
        ProjectManagerVisualActionContentLayout{
            .iconX = iconX,
            .textX = iconX + kActionTextColumnOffset,
        });
}

auto ResolveProjectManagerVisualCenteredContentLayout(float containerWidth, float iconWidth,
                                                      float gap, float textWidth)
    -> Result<ProjectManagerVisualActionContentLayout> {
    const float contentWidth = iconWidth + gap + textWidth;
    if (!std::isfinite(containerWidth) || !std::isfinite(iconWidth) || !std::isfinite(gap) ||
        !std::isfinite(textWidth) || containerWidth <= 0.0F || iconWidth <= 0.0F || gap < 0.0F ||
        textWidth < 0.0F || contentWidth > containerWidth) {
        return Result<ProjectManagerVisualActionContentLayout>::Err(
            ErrorCode::InvalidData,
            "ProjectManager visual preview cannot center icon and text content");
    }

    const float iconX = (containerWidth - contentWidth) * 0.5F;
    return Result<ProjectManagerVisualActionContentLayout>::Ok(
        ProjectManagerVisualActionContentLayout{
            .iconX = iconX,
            .textX = iconX + iconWidth + gap,
        });
}

auto ResolveProjectManagerVisualButtonVerticalLayout(float buttonHeight, float iconHeight,
                                                     float textHeight)
    -> Result<ProjectManagerVisualButtonVerticalLayout> {
    if (!std::isfinite(buttonHeight) || !std::isfinite(iconHeight) || !std::isfinite(textHeight) ||
        buttonHeight <= 0.0F || iconHeight <= 0.0F || textHeight <= 0.0F ||
        iconHeight > buttonHeight || textHeight > buttonHeight) {
        return Result<ProjectManagerVisualButtonVerticalLayout>::Err(
            ErrorCode::InvalidData,
            "ProjectManager visual preview button content cannot be vertically centered");
    }

    return Result<ProjectManagerVisualButtonVerticalLayout>::Ok(
        ProjectManagerVisualButtonVerticalLayout{
            .iconY = (buttonHeight - iconHeight) * 0.5F,
            .textY = (buttonHeight - textHeight) * 0.5F,
        });
}

} // namespace duct::editor
