#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_id.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

namespace duct::editor_widgets {

inline constexpr char kDuctDockEmptyStateTitle[] = "No editor open";
inline constexpr char kDuctDockEmptyStateDetail[] = "Drop a viewport or document here";
inline constexpr char kDuctDockEmptyStateAction[] = "Open Scene Viewport";

struct DuctDockEmptyStateMetrics {
    float contentWidth = 320.0F;
    float iconSize = 32.0F;
    float iconToTitleGap = 12.0F;
    float titleHeight = 22.0F;
    float titleToDetailGap = 4.0F;
    float detailHeight = 18.0F;
    float detailToActionGap = 16.0F;
    float actionWidth = 168.0F;
    float actionHeight = 28.0F;
    float actionRounding = 3.0F;
};

struct DuctDockEmptyStateStyle {
    ui_theme::UiFontBinding titleFont{};
    ui_theme::UiFontBinding detailFont{};
    dgui::DguiColor titleText = 0;
    dgui::DguiColor detailText = 0;
    dgui::DguiColor icon = 0;
    dgui::DguiColor actionSurface = 0;
    dgui::DguiColor actionSurfaceHovered = 0;
    dgui::DguiColor actionSurfacePressed = 0;
    dgui::DguiColor actionBorder = 0;
    dgui::DguiColor actionText = 0;
};

struct DuctDockEmptyStateDesc {
    dgui::DguiId id{};
    dgui::DguiRect centralRect{};
    DuctDockEmptyStateMetrics metrics{};
    DuctDockEmptyStateStyle style{};
    bool interactionEnabled = true;
};

struct DuctDockEmptyStateLayout {
    dgui::DguiRect centralRect{};
    dgui::DguiRect contentBounds{};
    dgui::DguiRect iconRect{};
    dgui::DguiRect titleRect{};
    dgui::DguiRect detailRect{};
    dgui::DguiRect actionRect{};
};

struct DuctDockEmptyStateResult {
    DuctDockEmptyStateLayout layout{};
    bool openSceneViewportRequested = false;
};

[[nodiscard]] auto ResolveDuctDockEmptyStateStyle(const ui_theme::UiThemeRuntimeTokens& tokens)
    -> Result<DuctDockEmptyStateStyle>;
[[nodiscard]] auto BuildDuctDockEmptyStateLayout(const DuctDockEmptyStateDesc& desc)
    -> Result<DuctDockEmptyStateLayout>;
[[nodiscard]] auto DrawDuctDockEmptyState(dgui::DguiCanvas& canvas,
                                          const DuctDockEmptyStateDesc& desc)
    -> Result<DuctDockEmptyStateResult>;

} // namespace duct::editor_widgets
