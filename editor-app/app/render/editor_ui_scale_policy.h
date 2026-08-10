#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/window_chrome.h"
#include "engine/ui/ui_runtime/ui_user_scale.h"

namespace duct::editor {

// The product minimum is expressed in logical UI units. User/accessibility scale
// enlarges that minimum; platform framebuffer DPI is applied later by Window.
[[nodiscard]] auto ResolveEditorWindowSizeConstraints(ui_runtime::UiUserScale scale)
    -> Result<platform::WindowSizeConstraints>;

[[nodiscard]] auto ResolveProjectManagerWindowSizeConstraints(ui_runtime::UiUserScale scale)
    -> Result<platform::WindowSizeConstraints>;

} // namespace duct::editor
