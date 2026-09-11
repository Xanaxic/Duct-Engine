#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/project_manager_responsive.h"
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include <string_view>

namespace duct::editor::project_manager {

struct Rect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
};

[[nodiscard]] inline auto ScaleRect(Rect rect, ui_runtime::LayoutScale scale) noexcept -> Rect {
    rect.x *= scale.Value();
    rect.y *= scale.Value();
    rect.width *= scale.Value();
    rect.height *= scale.Value();
    return rect;
}

struct SurfaceLayout {
    ResponsiveClass responsiveClass = ResponsiveClass::Wide;
    Rect navigation{};
    Rect toolbar{};
    Rect projectList{};
    Rect detailPanel{};
    Rect statusBar{};
    float outerMargin = 0.0F;
    float panelGap = 0.0F;
    float projectRowHeight = 0.0F;
    float projectRowGap = 0.0F;
    float thumbnailSize = 0.0F;
    bool detailIsDrawer = false;
    bool showLowPriorityMeta = true;
};

struct TemplateToolbarLayout {
    Rect allFilter{};
    Rect builtInFilter{};
    Rect customFilter{};
    Rect search{};
};

struct SettingsModalLayout {
    Rect modal{};
    Rect header{};
    Rect content{};
    Rect footer{};
    float contentPadding = 0.0F;
    float controlWidth = 0.0F;
    float rowHeight = 0.0F;
};

struct NewProjectModalLayout {
    Rect modal{};
    Rect header{};
    Rect content{};
    Rect footer{};
    Rect leftColumn{};
    Rect rightColumn{};
    float dividerX = 0.0F;
    float contentPadding = 0.0F;
};

struct SaveTemplateModalLayout {
    Rect modal{};
    Rect header{};
    Rect content{};
    Rect footer{};
    Rect leftColumn{};
    Rect rightColumn{};
    float dividerX = 0.0F;
    float contentPadding = 0.0F;
};

struct ConfirmationModalLayout {
    Rect modal{};
    Rect header{};
    Rect content{};
    Rect footer{};
};

struct FeedbackModalLayout {
    Rect modal{};
    Rect header{};
    Rect content{};
    Rect footer{};
    Rect summary{};
    Rect detail{};
};

struct TemplateDetailActionsLayout {
    Rect create{};
    Rect openFolder{};
    Rect deleteTemplate{};
    float compatibleEngineY = 0.0F;
    bool showDelete = false;
};

struct ActionContentLayout {
    float iconX = 0.0F;
    float textX = 0.0F;
};

struct ButtonVerticalLayout {
    float iconY = 0.0F;
    float textY = 0.0F;
};

inline constexpr float kChromeHeight = 64.0F;
inline constexpr float kTemplatePreviewAspectRatio = 16.0F / 9.0F;
inline constexpr float kTemplateCardGap = 10.0F;
inline constexpr float kTemplatePreferredMaxCardWidth = 360.0F;
inline constexpr float kNewProjectRightColumnWidth = 244.0F;
inline constexpr float kConfirmationModalWidth = 480.0F;

[[nodiscard]] auto ResolveSurfaceLayout(float width, float height) -> Result<SurfaceLayout>;

[[nodiscard]] auto ResolveTemplateToolbarLayout(float width, ResponsiveClass responsiveClass)
    -> Result<TemplateToolbarLayout>;

[[nodiscard]] auto ResolveSettingsModalLayout(float canvasWidth, float canvasHeight)
    -> Result<SettingsModalLayout>;

[[nodiscard]] auto
ResolveNewProjectModalLayout(float canvasWidth, float canvasHeight,
                             float preferredRightColumnWidth = kNewProjectRightColumnWidth)
    -> Result<NewProjectModalLayout>;

[[nodiscard]] auto ResolveSaveTemplateModalLayout(float canvasWidth, float canvasHeight)
    -> Result<SaveTemplateModalLayout>;

[[nodiscard]] auto
ResolveConfirmationModalLayout(float canvasWidth, float canvasHeight,
                               float preferredModalWidth = kConfirmationModalWidth)
    -> Result<ConfirmationModalLayout>;

[[nodiscard]] auto ResolveFeedbackModalLayout(float canvasWidth, float canvasHeight)
    -> Result<FeedbackModalLayout>;

[[nodiscard]] auto ResolveTemplateDetailActionsLayout(float panelWidth, float panelHeight,
                                                      bool customTemplate)
    -> Result<TemplateDetailActionsLayout>;

[[nodiscard]] auto ResolveTemplatePreviewHeight(float width) -> Result<float>;

[[nodiscard]] auto ResolveTemplateColumnCount(float availableWidth, ResponsiveClass responsiveClass)
    -> Result<int>;

[[nodiscard]] auto ResolveActionContentLayout(float buttonWidth) -> Result<ActionContentLayout>;

[[nodiscard]] auto ResolveAdaptiveActionContentLayout(float buttonWidth, float iconWidth, float gap,
                                                      float textWidth, float horizontalInset)
    -> Result<ActionContentLayout>;

[[nodiscard]] auto ResolveCenteredContentLayout(float containerWidth, float iconWidth, float gap,
                                                float textWidth) -> Result<ActionContentLayout>;

[[nodiscard]] auto ResolveButtonVerticalLayout(float buttonHeight, float iconHeight,
                                               float textHeight) -> Result<ButtonVerticalLayout>;

[[nodiscard]] auto ResolveTextButtonWidth(float minimumWidth, float labelWidth,
                                          float horizontalPadding) -> Result<float>;

} // namespace duct::editor::project_manager
