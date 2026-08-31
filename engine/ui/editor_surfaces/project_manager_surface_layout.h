#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/project_manager_responsive.h"
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include <string_view>

namespace duct::editor {

struct ProjectManagerRect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
};

[[nodiscard]] inline auto ScaleProjectManagerRect(ProjectManagerRect rect,
                                                  ui_runtime::UiLayoutScale scale) noexcept
    -> ProjectManagerRect {
    rect.x *= scale.Value();
    rect.y *= scale.Value();
    rect.width *= scale.Value();
    rect.height *= scale.Value();
    return rect;
}

struct ProjectManagerSurfaceLayout {
    ui::ProjectManagerResponsiveClass responsiveClass = ui::ProjectManagerResponsiveClass::Wide;
    ProjectManagerRect navigation{};
    ProjectManagerRect toolbar{};
    ProjectManagerRect projectList{};
    ProjectManagerRect detailPanel{};
    ProjectManagerRect statusBar{};
    float outerMargin = 0.0F;
    float panelGap = 0.0F;
    float projectRowHeight = 0.0F;
    float projectRowGap = 0.0F;
    float thumbnailSize = 0.0F;
    bool detailIsDrawer = false;
    bool showLowPriorityMeta = true;
};

struct ProjectManagerTemplateToolbarLayout {
    ProjectManagerRect allFilter{};
    ProjectManagerRect builtInFilter{};
    ProjectManagerRect customFilter{};
    ProjectManagerRect search{};
};

struct ProjectManagerSettingsModalLayout {
    ProjectManagerRect modal{};
    ProjectManagerRect header{};
    ProjectManagerRect content{};
    ProjectManagerRect footer{};
    float contentPadding = 0.0F;
    float controlWidth = 0.0F;
    float rowHeight = 0.0F;
};

struct ProjectManagerNewProjectModalLayout {
    ProjectManagerRect modal{};
    ProjectManagerRect header{};
    ProjectManagerRect content{};
    ProjectManagerRect footer{};
    ProjectManagerRect leftColumn{};
    ProjectManagerRect rightColumn{};
    float dividerX = 0.0F;
    float contentPadding = 0.0F;
};

struct ProjectManagerSaveTemplateModalLayout {
    ProjectManagerRect modal{};
    ProjectManagerRect header{};
    ProjectManagerRect content{};
    ProjectManagerRect footer{};
    ProjectManagerRect leftColumn{};
    ProjectManagerRect rightColumn{};
    float dividerX = 0.0F;
    float contentPadding = 0.0F;
};

struct ProjectManagerConfirmationModalLayout {
    ProjectManagerRect modal{};
    ProjectManagerRect header{};
    ProjectManagerRect content{};
    ProjectManagerRect footer{};
};

struct ProjectManagerStartupErrorModalLayout {
    ProjectManagerRect modal{};
    ProjectManagerRect header{};
    ProjectManagerRect content{};
    ProjectManagerRect footer{};
    ProjectManagerRect summary{};
    ProjectManagerRect detail{};
};

struct ProjectManagerTemplateDetailActionsLayout {
    ProjectManagerRect create{};
    ProjectManagerRect openFolder{};
    ProjectManagerRect deleteTemplate{};
    float compatibleEngineY = 0.0F;
    bool showDelete = false;
};

struct ProjectManagerActionContentLayout {
    float iconX = 0.0F;
    float textX = 0.0F;
};

struct ProjectManagerButtonVerticalLayout {
    float iconY = 0.0F;
    float textY = 0.0F;
};

inline constexpr float kProjectManagerChromeHeight = 64.0F;
inline constexpr float kProjectManagerTemplatePreviewAspectRatio = 16.0F / 9.0F;
inline constexpr float kProjectManagerTemplateCardGap = 10.0F;
inline constexpr float kProjectManagerTemplatePreferredMaxCardWidth = 360.0F;
inline constexpr float kProjectManagerNewProjectRightColumnWidth = 244.0F;
inline constexpr float kProjectManagerConfirmationModalWidth = 480.0F;

[[nodiscard]] auto ResolveProjectManagerSurfaceLayout(float width, float height)
    -> Result<ProjectManagerSurfaceLayout>;

[[nodiscard]] auto
ResolveProjectManagerTemplateToolbarLayout(float width,
                                           ui::ProjectManagerResponsiveClass responsiveClass)
    -> Result<ProjectManagerTemplateToolbarLayout>;

[[nodiscard]] auto ResolveProjectManagerSettingsModalLayout(float canvasWidth, float canvasHeight)
    -> Result<ProjectManagerSettingsModalLayout>;

[[nodiscard]] auto ResolveProjectManagerNewProjectModalLayout(
    float canvasWidth, float canvasHeight,
    float preferredRightColumnWidth = kProjectManagerNewProjectRightColumnWidth)
    -> Result<ProjectManagerNewProjectModalLayout>;

[[nodiscard]] auto ResolveProjectManagerSaveTemplateModalLayout(float canvasWidth,
                                                                float canvasHeight)
    -> Result<ProjectManagerSaveTemplateModalLayout>;

[[nodiscard]] auto ResolveProjectManagerConfirmationModalLayout(
    float canvasWidth, float canvasHeight,
    float preferredModalWidth = kProjectManagerConfirmationModalWidth)
    -> Result<ProjectManagerConfirmationModalLayout>;

[[nodiscard]] auto ResolveProjectManagerStartupErrorModalLayout(float canvasWidth,
                                                                float canvasHeight)
    -> Result<ProjectManagerStartupErrorModalLayout>;

[[nodiscard]] auto ResolveProjectManagerTemplateDetailActionsLayout(float panelWidth,
                                                                    float panelHeight,
                                                                    bool customTemplate)
    -> Result<ProjectManagerTemplateDetailActionsLayout>;

[[nodiscard]] auto ResolveProjectManagerTemplatePreviewHeight(float width) -> Result<float>;

[[nodiscard]] auto ResolveProjectManagerTemplateColumnCount(
    float availableWidth, ui::ProjectManagerResponsiveClass responsiveClass) -> Result<int>;

[[nodiscard]] auto ResolveProjectManagerActionContentLayout(float buttonWidth)
    -> Result<ProjectManagerActionContentLayout>;

[[nodiscard]] auto
ResolveProjectManagerAdaptiveActionContentLayout(float buttonWidth, float iconWidth, float gap,
                                                 float textWidth, float horizontalInset)
    -> Result<ProjectManagerActionContentLayout>;

[[nodiscard]] auto ResolveProjectManagerCenteredContentLayout(float containerWidth, float iconWidth,
                                                              float gap, float textWidth)
    -> Result<ProjectManagerActionContentLayout>;

[[nodiscard]] auto ResolveProjectManagerButtonVerticalLayout(float buttonHeight, float iconHeight,
                                                             float textHeight)
    -> Result<ProjectManagerButtonVerticalLayout>;

[[nodiscard]] auto ResolveProjectManagerTextButtonWidth(float minimumWidth, float labelWidth,
                                                        float horizontalPadding) -> Result<float>;

} // namespace duct::editor
