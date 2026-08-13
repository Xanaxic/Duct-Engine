#pragma once

// EditorServices — borrowed-services bag passed to menus/commands and product surfaces each
// frame. Avoids a global singleton: the workbench owns the service instances and
// hands out borrowed pointers via this struct.
//
// Required services are validated during EditorWorkbench initialization. Optional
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
class DguiFrame;
} // namespace duct::dgui

namespace duct::platform {
class Window;
} // namespace duct::platform

namespace duct::editor_framework {

class EditorReflectionContext;
struct EditContext;
class EditorMenuRegistry;
class EditorCommandRegistry;
class EditorDocumentRegistry;

} // namespace duct::editor_framework

namespace duct::editor {
class EditorToolManager;
} // namespace duct::editor

// EditorInputSystem lives in editor_framework (not duct::editor) per spec §5.1.
// Forward-declared here; the full definition is in editor_input_system.h.

namespace duct::editor_framework {

class EditorInputSystem;

struct EditorServices {
    // Required at runtime.
    dgui::DguiFrame* dguiFrame = nullptr;
    ui_theme::UiThemeRuntimeStore* theme = nullptr;
    EditorReflectionContext* reflection = nullptr;
    EditContext* editContext = nullptr;

    EditorMenuRegistry* menus = nullptr;
    EditorCommandRegistry* commands = nullptr;

    EditorInputSystem* input = nullptr;
    duct::editor::EditorToolManager* tools = nullptr;
    std::string_view activeToolName{};
    EditorDocumentRegistry* documents = nullptr;
    duct::editor::EditorProjectSession* projectSession = nullptr;
    duct::platform::Window* ownerWindow = nullptr;
    float chromeTopInset = 0.0F;
};

} // namespace duct::editor_framework
