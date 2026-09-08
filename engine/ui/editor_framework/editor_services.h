#pragma once

// Services — borrowed-services bag passed to commands and product surfaces each
// frame. Avoids a global singleton: the workbench owns the service instances and
// hands out borrowed pointers via this struct.
//
// Required services are validated during Workbench initialization. Optional
// services stay nullable until their owning subsystem is present; callers that
// require one must return Result Err rather than silently skipping work.

#include "engine/ui/editor_framework/editor_command_context.h"
#include "engine/ui/editor_framework/editor_project_session.h"
#include <cstdint>
#include <string_view>

namespace duct::ui_theme {
class UiThemeRuntimeStore;
} // namespace duct::ui_theme

namespace duct::dgui {
class Frame;
} // namespace duct::dgui

namespace duct::platform {
class Window;
} // namespace duct::platform

namespace duct::editor_framework {

class ReflectionContext;
struct EditContext;
class DocumentRegistry;

} // namespace duct::editor_framework

namespace duct::editor {
class ToolManager;
} // namespace duct::editor

// InputSystem lives in editor_framework (not duct::editor) per spec §5.1.
// Forward-declared here; the full definition is in editor_input_system.h.

namespace duct::editor_framework {

class InputSystem;

struct Services {
    // Required at runtime.
    dgui::Frame* dguiFrame = nullptr;
    ui_theme::UiThemeRuntimeStore* theme = nullptr;
    ReflectionContext* reflection = nullptr;
    EditContext* editContext = nullptr;

    InputSystem* input = nullptr;
    duct::editor::ToolManager* tools = nullptr;
    std::string_view activeToolName{};
    DocumentRegistry* documents = nullptr;
    duct::editor::ProjectSession* projectSession = nullptr;
    duct::platform::Window* ownerWindow = nullptr;
    float chromeTopInset = 0.0F;
};

} // namespace duct::editor_framework
