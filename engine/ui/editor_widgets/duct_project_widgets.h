#pragma once

#include "engine/ui/dgui/dgui_context.h"

#include "engine/core/error/result.h"
#include "engine/ui/editor_widgets/duct_widget_action.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"

namespace duct::editor_widgets {

enum class DuctProjectRowState {
    Valid,
    Missing,
    Corrupt,
};

struct DuctProjectRowDesc {
    const char* displayName = nullptr;
    const char* path = nullptr;
    DuctProjectRowState state = DuctProjectRowState::Valid;
    bool favorite = false;
    const char* lastOpenedText = nullptr;
    bool selected = false;
    bool disabled = false;
    DuctWidgetActionId favoriteActionId{};
    float width = 0.0F;
};

struct DuctProjectRowResult {
    bool clicked = false;
    bool hovered = false;
    bool active = false;
    DuctWidgetActionId clickedActionId{};
};

[[nodiscard]] auto DuctProjectRow(const dgui::DguiContext& context,
                                  const DuctProjectRowDesc& desc) -> Result<DuctProjectRowResult>;

} // namespace duct::editor_widgets
