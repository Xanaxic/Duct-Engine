#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/project_manager_responsive.h"

#include <string_view>

namespace duct::editor {

struct ProjectManagerVisualRect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
};

struct ProjectManagerVisualPreviewLayout {
    ui::ProjectManagerResponsiveClass responsiveClass = ui::ProjectManagerResponsiveClass::Wide;
    ProjectManagerVisualRect navigation{};
    ProjectManagerVisualRect toolbar{};
    ProjectManagerVisualRect projectList{};
    ProjectManagerVisualRect detailPanel{};
    ProjectManagerVisualRect statusBar{};
    float outerMargin = 0.0F;
    float panelGap = 0.0F;
    float projectRowHeight = 0.0F;
    float projectRowGap = 0.0F;
    float thumbnailSize = 0.0F;
    bool detailIsDrawer = false;
    bool showLowPriorityMeta = true;
};

struct ProjectManagerTemplateToolbarLayout {
    ProjectManagerVisualRect allFilter{};
    ProjectManagerVisualRect builtInFilter{};
    ProjectManagerVisualRect customFilter{};
    ProjectManagerVisualRect search{};
};

struct ProjectManagerSettingsModalLayout {
    ProjectManagerVisualRect modal{};
    ProjectManagerVisualRect header{};
    ProjectManagerVisualRect content{};
    ProjectManagerVisualRect footer{};
    float contentPadding = 0.0F;
    float controlWidth = 0.0F;
    float rowHeight = 0.0F;
};

struct ProjectManagerNewProjectModalLayout {
    ProjectManagerVisualRect modal{};
    ProjectManagerVisualRect header{};
    ProjectManagerVisualRect content{};
    ProjectManagerVisualRect footer{};
    ProjectManagerVisualRect leftColumn{};
    ProjectManagerVisualRect rightColumn{};
    float dividerX = 0.0F;
    float contentPadding = 0.0F;
};

struct ProjectManagerSaveTemplateModalLayout {
    ProjectManagerVisualRect modal{};
    ProjectManagerVisualRect header{};
    ProjectManagerVisualRect content{};
    ProjectManagerVisualRect footer{};
    ProjectManagerVisualRect leftColumn{};
    ProjectManagerVisualRect rightColumn{};
    float dividerX = 0.0F;
    float contentPadding = 0.0F;
};

struct ProjectManagerConfirmationModalLayout {
    ProjectManagerVisualRect modal{};
    ProjectManagerVisualRect header{};
    ProjectManagerVisualRect content{};
    ProjectManagerVisualRect footer{};
};

struct ProjectManagerStartupErrorModalLayout {
    ProjectManagerVisualRect modal{};
    ProjectManagerVisualRect header{};
    ProjectManagerVisualRect content{};
    ProjectManagerVisualRect footer{};
    ProjectManagerVisualRect summary{};
    ProjectManagerVisualRect detail{};
};

struct ProjectManagerTemplateDetailActionsLayout {
    ProjectManagerVisualRect create{};
    ProjectManagerVisualRect openFolder{};
    ProjectManagerVisualRect deleteTemplate{};
    float compatibleEngineY = 0.0F;
    bool showDelete = false;
};

struct ProjectManagerVisualActionContentLayout {
    float iconX = 0.0F;
    float textX = 0.0F;
};

struct ProjectManagerVisualButtonVerticalLayout {
    float iconY = 0.0F;
    float textY = 0.0F;
};

inline constexpr float kProjectManagerVisualPreviewChromeHeight = 64.0F;
inline constexpr float kProjectManagerTemplatePreviewAspectRatio = 16.0F / 9.0F;

[[nodiscard]] auto ResolveProjectManagerVisualPreviewLayout(float width, float height)
    -> Result<ProjectManagerVisualPreviewLayout>;

[[nodiscard]] auto
ResolveProjectManagerTemplateToolbarLayout(float width,
                                           ui::ProjectManagerResponsiveClass responsiveClass)
    -> Result<ProjectManagerTemplateToolbarLayout>;

[[nodiscard]] auto ResolveProjectManagerSettingsModalLayout(float canvasWidth, float canvasHeight)
    -> Result<ProjectManagerSettingsModalLayout>;

[[nodiscard]] auto ResolveProjectManagerNewProjectModalLayout(float canvasWidth, float canvasHeight)
    -> Result<ProjectManagerNewProjectModalLayout>;

[[nodiscard]] auto ResolveProjectManagerSaveTemplateModalLayout(float canvasWidth,
                                                                float canvasHeight)
    -> Result<ProjectManagerSaveTemplateModalLayout>;

[[nodiscard]] auto ResolveProjectManagerConfirmationModalLayout(float canvasWidth,
                                                                float canvasHeight)
    -> Result<ProjectManagerConfirmationModalLayout>;

[[nodiscard]] auto ResolveProjectManagerStartupErrorModalLayout(float canvasWidth,
                                                                float canvasHeight)
    -> Result<ProjectManagerStartupErrorModalLayout>;

[[nodiscard]] auto ResolveProjectManagerTemplateDetailActionsLayout(float panelWidth,
                                                                    float panelHeight,
                                                                    bool customTemplate)
    -> Result<ProjectManagerTemplateDetailActionsLayout>;

[[nodiscard]] auto ResolveProjectManagerTemplatePreviewHeight(float width) -> Result<float>;

[[nodiscard]] auto ResolveProjectManagerVisualActionContentLayout(float buttonWidth)
    -> Result<ProjectManagerVisualActionContentLayout>;

[[nodiscard]] auto ResolveProjectManagerVisualCenteredContentLayout(float containerWidth,
                                                                    float iconWidth, float gap,
                                                                    float textWidth)
    -> Result<ProjectManagerVisualActionContentLayout>;

[[nodiscard]] auto ResolveProjectManagerVisualButtonVerticalLayout(float buttonHeight,
                                                                   float iconHeight,
                                                                   float textHeight)
    -> Result<ProjectManagerVisualButtonVerticalLayout>;

} // namespace duct::editor
