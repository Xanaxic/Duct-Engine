#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_id.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>
#include <optional>
#include <string_view>

namespace duct::editor_widgets {

enum class DuctTabKind : std::uint8_t {
    Basic,
    Pane,
    Workspace,
};

struct DuctTabDesc {
    dgui::DguiId id{};
    dgui::DguiRect rect{};
    std::string_view label{};
    DuctTabKind kind = DuctTabKind::Basic;
    ui_theme::UiFontRole fontRole = ui_theme::UiFontRole::Annotation;
    std::optional<ui_theme::EditorIconRole> icon{};
    bool selected = false;
    bool disabled = false;
    bool interactionEnabled = true;
    bool ghost = false;
    ui_runtime::UiLayoutScale scale;
};

struct DuctTabResult {
    dgui::DguiInteractionResult interaction{};
    dgui::DguiButtonInteractionState interactionState = dgui::DguiButtonInteractionState::Idle;
};

/// Draws one ordinary tab. Catalog Tab body is pending, so regional pixels stay as they are:
/// Basic label tabs match Hierarchy; Basic icon tabs match Work Tray; Pane tabs use compact rounded
/// chrome; Workspace keeps idle fill and selected accents. Drag, overflow, dirty, and context menu
/// stay on their owning composition or Workspace strip.
[[nodiscard]] auto DuctTab(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                           const DuctTabDesc& desc) -> Result<DuctTabResult>;

} // namespace duct::editor_widgets
