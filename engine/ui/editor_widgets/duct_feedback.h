#pragma once

#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_id.h"

#include "engine/core/error/result.h"
#include "engine/ui/editor_widgets/duct_widget_action.h"
#include <cstdint>
#include <string_view>

namespace duct::editor_widgets {

struct DuctFeedbackBannerDesc {
    dgui::DguiId id{};
    dgui::DguiRect rect{};
    std::string_view diagnostic{};
};

[[nodiscard]] auto DuctFeedbackBanner(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                                      const DuctFeedbackBannerDesc& desc) -> Result<void>;

enum class DuctModalSurfaceActionSlot : std::uint8_t {
    None,
    Primary,
    Secondary,
    Tertiary,
};

struct DuctModalSurfaceDesc {
    dgui::DguiId id{};
    const char* title = nullptr;
    const char* message = nullptr;
    const DuctWidgetActionDesc* primaryAction = nullptr;
    const DuctWidgetActionDesc* secondaryAction = nullptr;
    const DuctWidgetActionDesc* tertiaryAction = nullptr;
    DuctModalSurfaceActionSlot defaultFocusedAction = DuctModalSurfaceActionSlot::Primary;
    DuctModalSurfaceActionSlot confirmAction = DuctModalSurfaceActionSlot::Primary;
    DuctModalSurfaceActionSlot cancelAction = DuctModalSurfaceActionSlot::Tertiary;
    std::uint32_t activeModalDepth = 1;
    bool danger = false;
    float width = 0.0F;
};

struct DuctModalSurfaceResult {
    DuctWidgetActionId clickedActionId{};
    DuctWidgetActionId defaultFocusedActionId{};
    DuctWidgetActionId confirmActionId{};
    DuctWidgetActionId cancelActionId{};
};

[[nodiscard]] auto DuctModalSurface(const dgui::DguiContext& context,
                                    const DuctModalSurfaceDesc& desc)
    -> Result<DuctModalSurfaceResult>;

} // namespace duct::editor_widgets
