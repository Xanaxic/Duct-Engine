#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_id.h"
#include "engine/ui/dgui/dgui_widgets.h"

#include <cstdint>

namespace duct::editor_widgets {

enum class DuctRowKind : std::uint8_t {
    Tree,
    Property,
    Log,
    ProjectManagerProject,
};

struct DuctRowDesc {
    dgui::DguiId id{};
    dgui::DguiRect rect{};
    dgui::DguiRect primaryActionRect{};
    DuctRowKind kind = DuctRowKind::Tree;
    bool selected = false;
    bool dimmed = false;
    bool disabled = false;
    bool interactionEnabled = true;
    bool alternate = false;
    std::uint8_t alternateFillAlpha = 0;
    std::uint8_t hoverFillAlpha = 255;
    ui_runtime::UiLayoutScale scale;
};

struct DuctRowResult {
    dgui::DguiInteractionResult interaction{};
    dgui::DguiButtonInteractionState interactionState = dgui::DguiButtonInteractionState::Idle;
};

/// Draws ordinary TreeRow, PropertyRow, LogRow, or Project Manager project-row chrome. The caller
/// retains its domain content and actions; primaryActionRect excludes trailing actions from the
/// primary row interaction.
/// Property rows preserve the Inspector's existing business chrome while owning the editable
/// field hit area. Log rows preserve their existing alternating and hover fill alpha while their
/// surfaces retain severity rails, text, and expanded details. Catalog Row is pending, so this
/// recipe preserves the existing product pixels.
[[nodiscard]] auto DuctRow(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                           const DuctRowDesc& desc) -> Result<DuctRowResult>;

} // namespace duct::editor_widgets
