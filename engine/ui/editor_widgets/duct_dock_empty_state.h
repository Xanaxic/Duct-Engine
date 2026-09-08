#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_id.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

namespace duct::editor_widgets {

inline constexpr char kDockEmptyStateTitle[] = "No editor open";
inline constexpr char kDockEmptyStateDetail[] = "Drop a viewport or document here";
inline constexpr char kDockEmptyStateAction[] = "Open Scene Viewport";

struct DockEmptyStateMetrics {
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

struct DockEmptyStateStyle {
    ui_theme::UiFontBinding titleFont{};
    ui_theme::UiFontBinding detailFont{};
    dgui::Color titleText = 0;
    dgui::Color detailText = 0;
    dgui::Color icon = 0;
    dgui::Color actionSurface = 0;
    dgui::Color actionSurfaceHovered = 0;
    dgui::Color actionSurfacePressed = 0;
    dgui::Color actionBorder = 0;
    dgui::Color actionText = 0;
};

struct DockEmptyStateDesc {
    dgui::Id id{};
    dgui::Rect centralRect{};
    DockEmptyStateMetrics metrics{};
    DockEmptyStateStyle style{};
    bool interactionEnabled = true;
};

struct DockEmptyStateLayout {
    dgui::Rect centralRect{};
    dgui::Rect contentBounds{};
    dgui::Rect iconRect{};
    dgui::Rect titleRect{};
    dgui::Rect detailRect{};
    dgui::Rect actionRect{};
};

struct DockEmptyStateResult {
    DockEmptyStateLayout layout{};
    bool openSceneViewportRequested = false;
};

[[nodiscard]] auto ResolveDockEmptyStateStyle(const ui_theme::UiThemeRuntimeTokens& tokens)
    -> Result<DockEmptyStateStyle>;
[[nodiscard]] auto BuildDockEmptyStateLayout(const DockEmptyStateDesc& desc)
    -> Result<DockEmptyStateLayout>;
[[nodiscard]] auto DrawDockEmptyState(dgui::Canvas& canvas,
                                          const DockEmptyStateDesc& desc)
    -> Result<DockEmptyStateResult>;

} // namespace duct::editor_widgets
