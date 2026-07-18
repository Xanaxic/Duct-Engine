#include "engine/ui/editor_surfaces/project_manager_surface_layout.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <cmath>
#include <limits>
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
constexpr float kSettingsModalWidth = 640.0F;
constexpr float kSettingsModalPreferredHeight = 600.0F;
constexpr float kSettingsModalEdgeMargin = 16.0F;
constexpr float kSettingsHeaderHeight = 58.0F;
constexpr float kSettingsFooterHeight = 64.0F;
constexpr float kSettingsContentPadding = 20.0F;
constexpr float kSettingsControlWidth = 300.0F;
constexpr float kSettingsRowHeight = 48.0F;
constexpr float kNewProjectModalWidth = 720.0F;
constexpr float kNewProjectModalPreferredHeight = 540.0F;
constexpr float kNewProjectModalEdgeMargin = 16.0F;
constexpr float kNewProjectHeaderHeight = 58.0F;
constexpr float kNewProjectFooterHeight = 64.0F;
constexpr float kNewProjectContentPadding = 20.0F;
constexpr float kNewProjectColumnGap = 28.0F;
constexpr float kNewProjectMinimumLeftColumnWidth = 320.0F;
constexpr float kSaveTemplateModalWidth = 720.0F;
constexpr float kSaveTemplateModalPreferredHeight = 560.0F;
constexpr float kSaveTemplateModalEdgeMargin = 16.0F;
constexpr float kSaveTemplateHeaderHeight = 58.0F;
constexpr float kSaveTemplateFooterHeight = 64.0F;
constexpr float kSaveTemplateContentPadding = 20.0F;
constexpr float kSaveTemplateColumnGap = 28.0F;
constexpr float kSaveTemplateRightColumnWidth = 244.0F;
constexpr float kConfirmationModalHeight = 230.0F;
constexpr float kConfirmationModalEdgeMargin = 16.0F;
constexpr float kConfirmationHeaderHeight = 58.0F;
constexpr float kConfirmationFooterHeight = 64.0F;
constexpr float kStartupErrorModalWidth = 560.0F;
constexpr float kStartupErrorModalHeight = 244.0F;
constexpr float kStartupErrorContentPadding = 20.0F;
constexpr float kStartupErrorSummaryTop = 14.0F;
constexpr float kStartupErrorSummaryHeight = 24.0F;
constexpr float kStartupErrorDetailTop = 47.0F;
constexpr float kStartupErrorDetailHeight = 59.0F;

} // namespace

auto ResolveProjectManagerSurfaceLayout(float width, float height)
    -> Result<ProjectManagerSurfaceLayout> {
    if (!std::isfinite(width) || !std::isfinite(height) || width < kMinimumWidth ||
        height < kMinimumHeight) {
        return Result<ProjectManagerSurfaceLayout>::Err(
            ErrorCode::InvalidData,
            "ProjectManager surface canvas cannot preserve the reference layout",
            duct::ErrorSubsystem::Editor);
    }

    auto responsive = ui::ResolveProjectManagerResponsiveLayout(width);
    if (responsive.IsErr()) {
        return Result<ProjectManagerSurfaceLayout>::Err(std::move(responsive).TakeError());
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
        return Result<ProjectManagerSurfaceLayout>::Err(
            ErrorCode::InvalidData, "ProjectManager surface canvas resolved an invalid body region",
            duct::ErrorSubsystem::Editor);
    }

    return Result<ProjectManagerSurfaceLayout>::Ok(ProjectManagerSurfaceLayout{
        .responsiveClass = responsiveClass,
        .navigation =
            ProjectManagerRect{
                .x = 0.0F,
                .y = 0.0F,
                .width = width,
                .height = kNavigationHeight,
            },
        .toolbar =
            ProjectManagerRect{
                .x = 0.0F,
                .y = kNavigationHeight,
                .width = width,
                .height = toolbarHeight,
            },
        .projectList =
            ProjectManagerRect{
                .x = outerMargin,
                .y = bodyY,
                .width = listWidth,
                .height = bodyHeight,
            },
        .detailPanel =
            ProjectManagerRect{
                .x = narrow ? width - detailWidth : outerMargin + listWidth + kPanelGap,
                .y = bodyY,
                .width = detailWidth,
                .height = bodyHeight,
            },
        .statusBar =
            ProjectManagerRect{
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
            "ProjectManager template toolbar cannot preserve the minimum canvas width",
            duct::ErrorSubsystem::Editor);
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
            ProjectManagerRect{
                .x = outerMargin,
                .y = kTemplateToolbarTop,
                .width = kTemplateAllFilterWidth,
                .height = kTemplateToolbarControlHeight,
            },
        .builtInFilter =
            ProjectManagerRect{
                .x = builtInX,
                .y = kTemplateToolbarTop,
                .width = kTemplateBuiltInFilterWidth,
                .height = kTemplateToolbarControlHeight,
            },
        .customFilter =
            ProjectManagerRect{
                .x = customX,
                .y = kTemplateToolbarTop,
                .width = kTemplateCustomFilterWidth,
                .height = kTemplateToolbarControlHeight,
            },
        .search =
            ProjectManagerRect{
                .x = width - outerMargin - searchWidth,
                .y = searchTop,
                .width = searchWidth,
                .height = kTemplateToolbarControlHeight,
            },
    });
}

auto ResolveProjectManagerSettingsModalLayout(float canvasWidth, float canvasHeight)
    -> Result<ProjectManagerSettingsModalLayout> {
    if (!std::isfinite(canvasWidth) || !std::isfinite(canvasHeight) ||
        canvasWidth < kMinimumWidth || canvasHeight < kMinimumHeight) {
        return Result<ProjectManagerSettingsModalLayout>::Err(
            ErrorCode::InvalidData, "ProjectManager settings modal requires a valid preview canvas",
            duct::ErrorSubsystem::Editor);
    }

    const float modalWidth =
        std::min(kSettingsModalWidth, canvasWidth - kSettingsModalEdgeMargin * 2.0F);
    const float modalHeight =
        std::min(kSettingsModalPreferredHeight, canvasHeight - kSettingsModalEdgeMargin * 2.0F);
    const float modalX = (canvasWidth - modalWidth) * 0.5F;
    const float modalY = (canvasHeight - modalHeight) * 0.5F;
    const float contentHeight = modalHeight - kSettingsHeaderHeight - kSettingsFooterHeight;
    if (modalWidth <= 0.0F || contentHeight <= 0.0F ||
        kSettingsControlWidth + kSettingsContentPadding * 2.0F >= modalWidth) {
        return Result<ProjectManagerSettingsModalLayout>::Err(
            ErrorCode::InvalidData,
            "ProjectManager settings modal cannot preserve its content columns",
            duct::ErrorSubsystem::Editor);
    }

    return Result<ProjectManagerSettingsModalLayout>::Ok(ProjectManagerSettingsModalLayout{
        .modal =
            ProjectManagerRect{
                .x = modalX,
                .y = modalY,
                .width = modalWidth,
                .height = modalHeight,
            },
        .header =
            ProjectManagerRect{
                .x = modalX,
                .y = modalY,
                .width = modalWidth,
                .height = kSettingsHeaderHeight,
            },
        .content =
            ProjectManagerRect{
                .x = modalX,
                .y = modalY + kSettingsHeaderHeight,
                .width = modalWidth,
                .height = contentHeight,
            },
        .footer =
            ProjectManagerRect{
                .x = modalX,
                .y = modalY + modalHeight - kSettingsFooterHeight,
                .width = modalWidth,
                .height = kSettingsFooterHeight,
            },
        .contentPadding = kSettingsContentPadding,
        .controlWidth = kSettingsControlWidth,
        .rowHeight = kSettingsRowHeight,
    });
}

auto ResolveProjectManagerNewProjectModalLayout(float canvasWidth, float canvasHeight,
                                                float preferredRightColumnWidth)
    -> Result<ProjectManagerNewProjectModalLayout> {
    if (!std::isfinite(canvasWidth) || !std::isfinite(canvasHeight) ||
        !std::isfinite(preferredRightColumnWidth) || preferredRightColumnWidth <= 0.0F ||
        canvasWidth < kMinimumWidth || canvasHeight < kMinimumHeight) {
        return Result<ProjectManagerNewProjectModalLayout>::Err(
            ErrorCode::InvalidData,
            "ProjectManager new project modal requires a valid preview canvas",
            duct::ErrorSubsystem::Editor);
    }

    const float preferredModalWidth =
        kNewProjectModalWidth +
        std::max(0.0F, preferredRightColumnWidth - kProjectManagerNewProjectRightColumnWidth);
    const float modalWidth =
        std::min(preferredModalWidth, canvasWidth - kNewProjectModalEdgeMargin * 2.0F);
    const float modalHeight =
        std::min(kNewProjectModalPreferredHeight, canvasHeight - kNewProjectModalEdgeMargin * 2.0F);
    const float modalX = (canvasWidth - modalWidth) * 0.5F;
    const float modalY = (canvasHeight - modalHeight) * 0.5F;
    const float contentY = modalY + kNewProjectHeaderHeight;
    const float contentHeight = modalHeight - kNewProjectHeaderHeight - kNewProjectFooterHeight;
    const float innerWidth = modalWidth - kNewProjectContentPadding * 2.0F;
    const float maximumRightColumnWidth =
        innerWidth - kNewProjectColumnGap - kNewProjectMinimumLeftColumnWidth;
    const float rightColumnWidth = std::min(preferredRightColumnWidth, maximumRightColumnWidth);
    const float leftColumnWidth = innerWidth - kNewProjectColumnGap - rightColumnWidth;
    if (modalWidth <= 0.0F || contentHeight <= 0.0F || leftColumnWidth <= 0.0F) {
        return Result<ProjectManagerNewProjectModalLayout>::Err(
            ErrorCode::InvalidData,
            "ProjectManager new project modal cannot preserve its content columns",
            duct::ErrorSubsystem::Editor);
    }

    const float leftX = modalX + kNewProjectContentPadding;
    const float rightX = leftX + leftColumnWidth + kNewProjectColumnGap;
    return Result<ProjectManagerNewProjectModalLayout>::Ok(ProjectManagerNewProjectModalLayout{
        .modal =
            ProjectManagerRect{
                .x = modalX,
                .y = modalY,
                .width = modalWidth,
                .height = modalHeight,
            },
        .header =
            ProjectManagerRect{
                .x = modalX,
                .y = modalY,
                .width = modalWidth,
                .height = kNewProjectHeaderHeight,
            },
        .content =
            ProjectManagerRect{
                .x = modalX,
                .y = contentY,
                .width = modalWidth,
                .height = contentHeight,
            },
        .footer =
            ProjectManagerRect{
                .x = modalX,
                .y = modalY + modalHeight - kNewProjectFooterHeight,
                .width = modalWidth,
                .height = kNewProjectFooterHeight,
            },
        .leftColumn =
            ProjectManagerRect{
                .x = leftX,
                .y = contentY + kNewProjectContentPadding,
                .width = leftColumnWidth,
                .height = contentHeight - kNewProjectContentPadding * 2.0F,
            },
        .rightColumn =
            ProjectManagerRect{
                .x = rightX,
                .y = contentY + kNewProjectContentPadding,
                .width = rightColumnWidth,
                .height = contentHeight - kNewProjectContentPadding * 2.0F,
            },
        .dividerX = leftX + leftColumnWidth + kNewProjectColumnGap * 0.5F,
        .contentPadding = kNewProjectContentPadding,
    });
}

auto ResolveProjectManagerTemplatePreviewHeight(float width) -> Result<float> {
    if (!std::isfinite(width) || width <= 0.0F) {
        return Result<float>::Err(ErrorCode::InvalidData,
                                  "ProjectManager template preview width must be positive",
                                  duct::ErrorSubsystem::Editor);
    }
    return Result<float>::Ok(width / kProjectManagerTemplatePreviewAspectRatio);
}

auto ResolveProjectManagerTemplateColumnCount(float availableWidth,
                                              ui::ProjectManagerResponsiveClass responsiveClass)
    -> Result<int> {
    if (!std::isfinite(availableWidth) || availableWidth <= 0.0F) {
        return Result<int>::Err(ErrorCode::InvalidData,
                                "ProjectManager template grid width must be positive",
                                duct::ErrorSubsystem::Editor);
    }

    const int minimumColumns = responsiveClass == ui::ProjectManagerResponsiveClass::Wide ? 3 : 2;
    if (responsiveClass != ui::ProjectManagerResponsiveClass::Wide) {
        return Result<int>::Ok(minimumColumns);
    }

    const double desiredColumns =
        std::ceil((static_cast<double>(availableWidth) + kProjectManagerTemplateCardGap) /
                  (kProjectManagerTemplatePreferredMaxCardWidth + kProjectManagerTemplateCardGap));
    if (desiredColumns > static_cast<double>(std::numeric_limits<int>::max())) {
        return Result<int>::Err(ErrorCode::InvalidData,
                                "ProjectManager template grid width exceeds supported columns",
                                duct::ErrorSubsystem::Editor);
    }
    return Result<int>::Ok(std::max(minimumColumns, static_cast<int>(desiredColumns)));
}

auto ResolveProjectManagerActionContentLayout(float buttonWidth)
    -> Result<ProjectManagerActionContentLayout> {
    if (!std::isfinite(buttonWidth) || buttonWidth < kMinimumActionButtonWidth) {
        return Result<ProjectManagerActionContentLayout>::Err(
            ErrorCode::InvalidData,
            "ProjectManager surface action button cannot preserve aligned content columns",
            duct::ErrorSubsystem::Editor);
    }

    const float iconX = buttonWidth * kActionIconColumnRatio;
    return Result<ProjectManagerActionContentLayout>::Ok(ProjectManagerActionContentLayout{
        .iconX = iconX,
        .textX = iconX + kActionTextColumnOffset,
    });
}

auto ResolveProjectManagerAdaptiveActionContentLayout(float buttonWidth, float iconWidth, float gap,
                                                      float textWidth, float horizontalInset)
    -> Result<ProjectManagerActionContentLayout> {
    if (!std::isfinite(buttonWidth) || !std::isfinite(iconWidth) || !std::isfinite(gap) ||
        !std::isfinite(textWidth) || !std::isfinite(horizontalInset) || buttonWidth <= 0.0F ||
        iconWidth <= 0.0F || gap < 0.0F || textWidth < 0.0F || horizontalInset < 0.0F ||
        horizontalInset * 2.0F >= buttonWidth) {
        return Result<ProjectManagerActionContentLayout>::Err(
            ErrorCode::InvalidData,
            "ProjectManager adaptive action content inputs must preserve the button bounds",
            duct::ErrorSubsystem::Editor);
    }

    auto columns = ResolveProjectManagerActionContentLayout(buttonWidth);
    if (columns.IsErr()) {
        return Result<ProjectManagerActionContentLayout>::Err(std::move(columns).TakeError());
    }
    const ProjectManagerActionContentLayout columnLayout = columns.Unwrap();
    if (columnLayout.iconX >= horizontalInset &&
        columnLayout.textX + textWidth <= buttonWidth - horizontalInset) {
        return Result<ProjectManagerActionContentLayout>::Ok(columnLayout);
    }

    auto centered = ResolveProjectManagerCenteredContentLayout(buttonWidth - horizontalInset * 2.0F,
                                                               iconWidth, gap, textWidth);
    if (centered.IsErr()) {
        return Result<ProjectManagerActionContentLayout>::Err(std::move(centered).TakeError());
    }
    ProjectManagerActionContentLayout centeredLayout = centered.Unwrap();
    centeredLayout.iconX += horizontalInset;
    centeredLayout.textX += horizontalInset;
    return Result<ProjectManagerActionContentLayout>::Ok(centeredLayout);
}

auto ResolveProjectManagerSaveTemplateModalLayout(float canvasWidth, float canvasHeight)
    -> Result<ProjectManagerSaveTemplateModalLayout> {
    if (!std::isfinite(canvasWidth) || !std::isfinite(canvasHeight) ||
        canvasWidth < kMinimumWidth || canvasHeight < kMinimumHeight) {
        return Result<ProjectManagerSaveTemplateModalLayout>::Err(
            ErrorCode::InvalidData,
            "ProjectManager save template modal requires a valid preview canvas",
            duct::ErrorSubsystem::Editor);
    }

    const float modalWidth =
        std::min(kSaveTemplateModalWidth, canvasWidth - kSaveTemplateModalEdgeMargin * 2.0F);
    const float modalHeight = std::min(kSaveTemplateModalPreferredHeight,
                                       canvasHeight - kSaveTemplateModalEdgeMargin * 2.0F);
    const float modalX = (canvasWidth - modalWidth) * 0.5F;
    const float modalY = (canvasHeight - modalHeight) * 0.5F;
    const float contentY = modalY + kSaveTemplateHeaderHeight;
    const float contentHeight = modalHeight - kSaveTemplateHeaderHeight - kSaveTemplateFooterHeight;
    const float innerWidth = modalWidth - kSaveTemplateContentPadding * 2.0F;
    const float leftColumnWidth =
        innerWidth - kSaveTemplateColumnGap - kSaveTemplateRightColumnWidth;
    if (modalWidth <= 0.0F || contentHeight <= 0.0F || leftColumnWidth <= 0.0F) {
        return Result<ProjectManagerSaveTemplateModalLayout>::Err(
            ErrorCode::InvalidData,
            "ProjectManager save template modal cannot preserve its content columns",
            duct::ErrorSubsystem::Editor);
    }

    const float leftX = modalX + kSaveTemplateContentPadding;
    const float rightX = leftX + leftColumnWidth + kSaveTemplateColumnGap;
    return Result<ProjectManagerSaveTemplateModalLayout>::Ok(ProjectManagerSaveTemplateModalLayout{
        .modal = {modalX, modalY, modalWidth, modalHeight},
        .header = {modalX, modalY, modalWidth, kSaveTemplateHeaderHeight},
        .content = {modalX, contentY, modalWidth, contentHeight},
        .footer = {modalX, modalY + modalHeight - kSaveTemplateFooterHeight, modalWidth,
                   kSaveTemplateFooterHeight},
        .leftColumn = {leftX, contentY + kSaveTemplateContentPadding, leftColumnWidth,
                       contentHeight - kSaveTemplateContentPadding * 2.0F},
        .rightColumn = {rightX, contentY + kSaveTemplateContentPadding,
                        kSaveTemplateRightColumnWidth,
                        contentHeight - kSaveTemplateContentPadding * 2.0F},
        .dividerX = leftX + leftColumnWidth + kSaveTemplateColumnGap * 0.5F,
        .contentPadding = kSaveTemplateContentPadding,
    });
}

auto ResolveProjectManagerConfirmationModalLayout(float canvasWidth, float canvasHeight,
                                                  float preferredModalWidth)
    -> Result<ProjectManagerConfirmationModalLayout> {
    if (!std::isfinite(canvasWidth) || !std::isfinite(canvasHeight) ||
        !std::isfinite(preferredModalWidth) || preferredModalWidth <= 0.0F ||
        canvasWidth < kMinimumWidth || canvasHeight < kMinimumHeight) {
        return Result<ProjectManagerConfirmationModalLayout>::Err(
            ErrorCode::InvalidData,
            "ProjectManager confirmation modal requires a valid preview canvas",
            duct::ErrorSubsystem::Editor);
    }

    const float width =
        std::min(std::max(kProjectManagerConfirmationModalWidth, preferredModalWidth),
                 canvasWidth - kConfirmationModalEdgeMargin * 2.0F);
    const float height =
        std::min(kConfirmationModalHeight, canvasHeight - kConfirmationModalEdgeMargin * 2.0F);
    const float x = (canvasWidth - width) * 0.5F;
    const float y = (canvasHeight - height) * 0.5F;
    const float contentHeight = height - kConfirmationHeaderHeight - kConfirmationFooterHeight;
    if (width <= 0.0F || contentHeight <= 0.0F) {
        return Result<ProjectManagerConfirmationModalLayout>::Err(
            ErrorCode::InvalidData,
            "ProjectManager confirmation modal cannot preserve its content regions",
            duct::ErrorSubsystem::Editor);
    }

    return Result<ProjectManagerConfirmationModalLayout>::Ok(ProjectManagerConfirmationModalLayout{
        .modal = {x, y, width, height},
        .header = {x, y, width, kConfirmationHeaderHeight},
        .content = {x, y + kConfirmationHeaderHeight, width, contentHeight},
        .footer = {x, y + height - kConfirmationFooterHeight, width, kConfirmationFooterHeight},
    });
}

auto ResolveProjectManagerStartupErrorModalLayout(float canvasWidth, float canvasHeight)
    -> Result<ProjectManagerStartupErrorModalLayout> {
    if (!std::isfinite(canvasWidth) || !std::isfinite(canvasHeight) ||
        canvasWidth < kMinimumWidth || canvasHeight < kMinimumHeight) {
        return Result<ProjectManagerStartupErrorModalLayout>::Err(
            ErrorCode::InvalidData,
            "ProjectManager startup error modal requires a valid preview canvas",
            duct::ErrorSubsystem::Editor);
    }

    const float width =
        std::min(kStartupErrorModalWidth, canvasWidth - kConfirmationModalEdgeMargin * 2.0F);
    const float height =
        std::min(kStartupErrorModalHeight, canvasHeight - kConfirmationModalEdgeMargin * 2.0F);
    const float x = (canvasWidth - width) * 0.5F;
    const float y = (canvasHeight - height) * 0.5F;
    const float contentHeight = height - kConfirmationHeaderHeight - kConfirmationFooterHeight;
    if (width <= 0.0F || contentHeight <= 0.0F) {
        return Result<ProjectManagerStartupErrorModalLayout>::Err(
            ErrorCode::InvalidData,
            "ProjectManager startup error modal cannot preserve its content regions",
            duct::ErrorSubsystem::Editor);
    }

    const float contentY = y + kConfirmationHeaderHeight;
    const float textWidth = width - kStartupErrorContentPadding * 2.0F;
    return Result<ProjectManagerStartupErrorModalLayout>::Ok(ProjectManagerStartupErrorModalLayout{
        .modal = {x, y, width, height},
        .header = {x, y, width, kConfirmationHeaderHeight},
        .content = {x, contentY, width, contentHeight},
        .footer = {x, y + height - kConfirmationFooterHeight, width, kConfirmationFooterHeight},
        .summary = {x + kStartupErrorContentPadding, contentY + kStartupErrorSummaryTop, textWidth,
                    kStartupErrorSummaryHeight},
        .detail = {x + kStartupErrorContentPadding, contentY + kStartupErrorDetailTop, textWidth,
                   kStartupErrorDetailHeight},
    });
}

auto ResolveProjectManagerTemplateDetailActionsLayout(float panelWidth, float panelHeight,
                                                      bool customTemplate)
    -> Result<ProjectManagerTemplateDetailActionsLayout> {
    if (!std::isfinite(panelWidth) || !std::isfinite(panelHeight) || panelWidth <= 40.0F ||
        panelHeight < 260.0F) {
        return Result<ProjectManagerTemplateDetailActionsLayout>::Err(
            ErrorCode::InvalidData,
            "ProjectManager template detail panel cannot preserve its action layout",
            duct::ErrorSubsystem::Editor);
    }

    const bool compact = panelHeight < 520.0F;
    const float height = compact ? 36.0F : 48.0F;
    const float gap = compact ? 6.0F : 10.0F;
    const float actionCount = customTemplate ? 3.0F : 2.0F;
    const float totalHeight = height * actionCount + gap * (actionCount - 1.0F);
    const float startY = panelHeight - 10.0F - totalHeight;
    const float width = panelWidth - 40.0F;
    if (startY <= 0.0F || width <= 0.0F) {
        return Result<ProjectManagerTemplateDetailActionsLayout>::Err(
            ErrorCode::InvalidData,
            "ProjectManager template detail actions resolved outside the panel",
            duct::ErrorSubsystem::Editor);
    }

    return Result<ProjectManagerTemplateDetailActionsLayout>::Ok(
        ProjectManagerTemplateDetailActionsLayout{
            .create = {20.0F, startY, width, height},
            .openFolder = {20.0F, startY + height + gap, width, height},
            .deleteTemplate =
                customTemplate
                    ? ProjectManagerRect{20.0F, startY + (height + gap) * 2.0F, width, height}
                    : ProjectManagerRect{},
            .compatibleEngineY = startY - 30.0F,
            .showDelete = customTemplate,
        });
}

auto ResolveProjectManagerCenteredContentLayout(float containerWidth, float iconWidth, float gap,
                                                float textWidth)
    -> Result<ProjectManagerActionContentLayout> {
    const float contentWidth = iconWidth + gap + textWidth;
    if (!std::isfinite(containerWidth) || !std::isfinite(iconWidth) || !std::isfinite(gap) ||
        !std::isfinite(textWidth) || containerWidth <= 0.0F || iconWidth <= 0.0F || gap < 0.0F ||
        textWidth < 0.0F || contentWidth > containerWidth) {
        return Result<ProjectManagerActionContentLayout>::Err(
            ErrorCode::InvalidData, "ProjectManager surface cannot center icon and text content",
            duct::ErrorSubsystem::Editor);
    }

    const float iconX = (containerWidth - contentWidth) * 0.5F;
    return Result<ProjectManagerActionContentLayout>::Ok(ProjectManagerActionContentLayout{
        .iconX = iconX,
        .textX = iconX + iconWidth + gap,
    });
}

auto ResolveProjectManagerButtonVerticalLayout(float buttonHeight, float iconHeight,
                                               float textHeight)
    -> Result<ProjectManagerButtonVerticalLayout> {
    if (!std::isfinite(buttonHeight) || !std::isfinite(iconHeight) || !std::isfinite(textHeight) ||
        buttonHeight <= 0.0F || iconHeight <= 0.0F || textHeight <= 0.0F ||
        iconHeight > buttonHeight || textHeight > buttonHeight) {
        return Result<ProjectManagerButtonVerticalLayout>::Err(
            ErrorCode::InvalidData,
            "ProjectManager surface button content cannot be vertically centered",
            duct::ErrorSubsystem::Editor);
    }

    return Result<ProjectManagerButtonVerticalLayout>::Ok(ProjectManagerButtonVerticalLayout{
        .iconY = (buttonHeight - iconHeight) * 0.5F,
        .textY = (buttonHeight - textHeight) * 0.5F,
    });
}

auto ResolveProjectManagerTextButtonWidth(float minimumWidth, float labelWidth,
                                          float horizontalPadding) -> Result<float> {
    if (!std::isfinite(minimumWidth) || !std::isfinite(labelWidth) ||
        !std::isfinite(horizontalPadding) || minimumWidth <= 0.0F || labelWidth < 0.0F ||
        horizontalPadding < 0.0F) {
        return Result<float>::Err(ErrorCode::InvalidData,
                                  "ProjectManager text button width inputs must be finite",
                                  duct::ErrorSubsystem::Editor);
    }
    return Result<float>::Ok(std::max(minimumWidth, labelWidth + horizontalPadding * 2.0F));
}

} // namespace duct::editor
