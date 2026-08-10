#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_id.h"
#include "engine/ui/editor_widgets/duct_widget_action.h"

#include <span>

namespace duct::editor_widgets {

struct DuctDialogButtonDesc {
    DuctWidgetActionDesc action{};
    bool defaultFocused = false;
};

struct DuctDialogButtonRowDesc {
    dgui::DguiId id{};
    std::span<const DuctDialogButtonDesc> buttons{};
};

struct DuctDialogButtonRowResult {
    DuctWidgetActionId clickedActionId{};
    DuctWidgetActionId defaultFocusedActionId{};
};

/// Draws dialog actions in caller-provided order. Dialog rows accept Primary and Secondary roles
/// with Normal or destructive effects; Utility is reserved for modal chrome and tool actions.
[[nodiscard]] auto DuctDialogButtonRow(const dgui::DguiContext& context,
                                       const DuctDialogButtonRowDesc& desc)
    -> Result<DuctDialogButtonRowResult>;

} // namespace duct::editor_widgets
