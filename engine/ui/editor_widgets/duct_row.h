#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_id.h"
#include "engine/ui/dgui/dgui_widgets.h"

#include <cstdint>

namespace duct::editor_widgets {

enum class DuctRowKind : std::uint8_t {
    Tree,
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
    float scale = 1.0F;
};

struct DuctRowResult {
    dgui::DguiInteractionResult interaction{};
    dgui::DguiButtonInteractionState interactionState = dgui::DguiButtonInteractionState::Idle;
};

/// Draws ordinary TreeRow chrome. The caller retains tree semantics, content, and trailing
/// actions; primaryActionRect excludes those actions so their clicks cannot select the row.
/// Catalog Row is pending, so this recipe preserves the existing Hierarchy pixels.
[[nodiscard]] auto DuctRow(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                           const DuctRowDesc& desc) -> Result<DuctRowResult>;

} // namespace duct::editor_widgets
