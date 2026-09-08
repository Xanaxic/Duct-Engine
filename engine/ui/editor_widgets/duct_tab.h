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

enum class TabKind : std::uint8_t {
    Basic,
    Pane,
    Workspace,
};

struct TabDesc {
    dgui::Id id{};
    dgui::Rect rect{};
    std::string_view label{};
    TabKind kind = TabKind::Basic;
    ui_theme::UiFontRole fontRole = ui_theme::UiFontRole::Annotation;
    std::optional<ui_theme::EditorIconRole> icon{};
    bool selected = false;
    bool disabled = false;
    bool interactionEnabled = true;
    bool ghost = false;
    ui_runtime::UiLayoutScale scale;
};

struct TabResult {
    dgui::InteractionResult interaction{};
    dgui::ButtonInteractionState interactionState = dgui::ButtonInteractionState::Idle;
};

/// Draws one ordinary tab. Catalog Tab body is pending, so regional pixels stay as they are:
/// Basic label tabs match Hierarchy; Basic icon tabs match Work Tray; Pane tabs use compact rounded
/// chrome; Workspace keeps idle fill and selected accents. Drag, overflow, dirty, and context menu
/// stay on their owning composition or Workspace strip.
[[nodiscard]] auto Tab(const dgui::Context& context, dgui::Canvas& canvas,
                           const TabDesc& desc) -> Result<TabResult>;

} // namespace duct::editor_widgets
