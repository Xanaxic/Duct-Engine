#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_id.h"
#include "engine/ui/editor_widgets/duct_widget_action.h"

#include <span>

namespace duct::editor_widgets {

struct DialogButtonDesc {
    WidgetActionDesc action{};
    bool defaultFocused = false;
};

struct DialogButtonRowDesc {
    dgui::Id id{};
    std::span<const DialogButtonDesc> buttons{};
};

struct DialogButtonRowResult {
    WidgetActionId clickedActionId{};
    WidgetActionId defaultFocusedActionId{};
};

/// Draws dialog actions in caller-provided order. Dialog rows accept Primary and Secondary roles
/// with Normal or destructive effects; Utility is reserved for modal chrome and tool actions.
[[nodiscard]] auto DialogButtonRow(const dgui::Context& context,
                                       const DialogButtonRowDesc& desc)
    -> Result<DialogButtonRowResult>;

} // namespace duct::editor_widgets
