#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_id.h"

#include <cstdint>

namespace duct::editor_widgets {

enum class ScrollbarKind : std::uint8_t {
    WorkTray,
    Inspector,
    Hierarchy,
    AssetBrowser,
};

struct ScrollbarDesc {
    dgui::Id id{};
    dgui::Rect rect{};
    ScrollbarKind kind = ScrollbarKind::WorkTray;
    float contentHeight = 0.0F;
    float offset = 0.0F;
    float dragDeltaY = 0.0F;
    ui_runtime::UiLayoutScale scale;
    bool interactionEnabled = true;
};

struct ScrollbarResult {
    dgui::InteractionResult interaction{};
    float offset = 0.0F;
    bool visible = false;
    bool offsetChanged = false;
};

/// Draws the approved non-overlay scrollbar chrome for registered editor regions. Geometry and
/// offsets use physical canvas pixels; rect height is the visible content height. The caller
/// retains visibility, gutter reservation, wheel behavior, logical-unit conversion, auto-scroll
/// policy, and typed product intents.
[[nodiscard]] auto Scrollbar(const dgui::Context& context, dgui::Canvas& canvas,
                                 const ScrollbarDesc& desc) -> Result<ScrollbarResult>;

} // namespace duct::editor_widgets
