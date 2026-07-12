#pragma once

#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_id.h"

#include "engine/core/error/result.h"
#include "engine/ui/editor_widgets/duct_widget_action.h"

#include <span>

namespace duct::editor_widgets {

struct DuctViewportOverlayBadgeDesc {
    const char* label = nullptr;
};

struct DuctViewportOverlayStatDesc {
    dgui::DguiId id{};
    const char* label = nullptr;
    const char* value = nullptr;
};

struct DuctViewportOverlayDesc {
    dgui::DguiId id{};
    std::span<const DuctViewportOverlayBadgeDesc> badges{};
    std::span<const DuctViewportOverlayStatDesc> stats{};
    std::span<const DuctWidgetActionDesc> actions{};
    float width = 0.0F;
};

struct DuctViewportOverlayResult {
    DuctWidgetActionId clickedActionId{};
};

// Draws a grouped overlay strip and does not leave DGUI inline layout state active for the caller.
[[nodiscard]] auto DuctViewportOverlay(const dgui::DguiContext& context,
                                       const DuctViewportOverlayDesc& desc)
    -> Result<DuctViewportOverlayResult>;

} // namespace duct::editor_widgets
