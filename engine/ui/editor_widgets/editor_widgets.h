#pragma once

// Reusable stateless DGUI widget helpers. Pure presentation — no engine state, no ECS.
//
// Layer: ~L8 (depends on theme/runtime services; backend ownership stays above).
// Namespace: duct::editor_widgets

namespace duct::editor_widgets {

// Convenience umbrella for certified editor widget APIs.

} // namespace duct::editor_widgets

#include "engine/ui/editor_widgets/duct_action.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_card.h"
#include "engine/ui/editor_widgets/duct_checkbox.h"
#include "engine/ui/editor_widgets/duct_command_menu.h"
#include "engine/ui/editor_widgets/duct_dialog_button_row.h"
#include "engine/ui/editor_widgets/duct_feedback.h"
#include "engine/ui/editor_widgets/duct_panel_shell.h"
#include "engine/ui/editor_widgets/duct_row.h"
#include "engine/ui/editor_widgets/duct_scrollbar.h"
#include "engine/ui/editor_widgets/duct_search_field.h"
#include "engine/ui/editor_widgets/duct_structured_modal.h"
#include "engine/ui/editor_widgets/duct_tab.h"
#include "engine/ui/editor_widgets/duct_toolbar.h"
#include "engine/ui/editor_widgets/duct_widget_action.h"
