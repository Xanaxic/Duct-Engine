#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_id.h"

#include <cstdint>

namespace duct::editor_widgets {

enum class DuctScrollbarKind : std::uint8_t {
    WorkTray,
    Inspector,
    Hierarchy,
    AssetBrowser,
};

struct DuctScrollbarDesc {
    dgui::DguiId id{};
    dgui::DguiRect rect{};
    DuctScrollbarKind kind = DuctScrollbarKind::WorkTray;
    float contentHeight = 0.0F;
    float offset = 0.0F;
    float dragDeltaY = 0.0F;
    ui_runtime::UiLayoutScale scale;
    bool interactionEnabled = true;
};

struct DuctScrollbarResult {
    dgui::DguiInteractionResult interaction{};
    float offset = 0.0F;
    bool visible = false;
    bool offsetChanged = false;
};

/// Draws the approved non-overlay scrollbar chrome for registered editor regions. Geometry and
/// offsets use physical canvas pixels; rect height is the visible content height. The caller
/// retains visibility, gutter reservation, wheel behavior, logical-unit conversion, auto-scroll
/// policy, and typed product intents.
[[nodiscard]] auto DuctScrollbar(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                                 const DuctScrollbarDesc& desc) -> Result<DuctScrollbarResult>;

} // namespace duct::editor_widgets
