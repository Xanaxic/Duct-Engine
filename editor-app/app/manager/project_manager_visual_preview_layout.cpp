#include "editor-app/app/manager/project_manager_visual_preview_layout.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <cmath>

namespace duct::editor {

namespace {

constexpr float kMinimumWidth = 760.0F;
constexpr float kMinimumHeight = 560.0F;
constexpr float kNavigationHeight = 52.0F;
constexpr float kToolbarHeight = 76.0F;
constexpr float kStatusHeight = 52.0F;
constexpr float kBodyBottomGap = 20.0F;
constexpr float kOuterMargin = 24.0F;
constexpr float kPanelGap = 12.0F;
constexpr float kProjectRowHeight = 136.0F;
constexpr float kProjectRowGap = 8.0F;
constexpr float kMinimumActionButtonWidth = 160.0F;
constexpr float kActionIconColumnRatio = 0.28F;
constexpr float kActionTextColumnOffset = 30.0F;

} // namespace

auto ResolveProjectManagerVisualPreviewLayout(float width, float height)
    -> Result<ProjectManagerVisualPreviewLayout> {
    if (!std::isfinite(width) || !std::isfinite(height) || width < kMinimumWidth ||
        height < kMinimumHeight) {
        return Result<ProjectManagerVisualPreviewLayout>::Err(
            ErrorCode::InvalidData,
            "ProjectManager visual preview canvas cannot preserve the reference layout");
    }

    const float bodyY = kNavigationHeight + kToolbarHeight;
    const float bodyHeight = height - bodyY - kStatusHeight - kBodyBottomGap;
    const float detailWidth = std::clamp((width - kOuterMargin * 2.0F) * 0.25F, 300.0F, 360.0F);
    const float listWidth = width - (kOuterMargin * 2.0F) - kPanelGap - detailWidth;
    if (bodyHeight <= 0.0F || listWidth <= 0.0F) {
        return Result<ProjectManagerVisualPreviewLayout>::Err(
            ErrorCode::InvalidData,
            "ProjectManager visual preview canvas resolved an invalid body region");
    }

    return Result<ProjectManagerVisualPreviewLayout>::Ok(ProjectManagerVisualPreviewLayout{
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
                .height = kToolbarHeight,
            },
        .projectList =
            ProjectManagerVisualRect{
                .x = kOuterMargin,
                .y = bodyY,
                .width = listWidth,
                .height = bodyHeight,
            },
        .detailPanel =
            ProjectManagerVisualRect{
                .x = kOuterMargin + listWidth + kPanelGap,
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
        .outerMargin = kOuterMargin,
        .panelGap = kPanelGap,
        .projectRowHeight = kProjectRowHeight,
        .projectRowGap = kProjectRowGap,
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
