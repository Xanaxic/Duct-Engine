#pragma once

// EditorServices — borrowed-services bag passed to panels/menus/commands each
// frame. Avoids a global singleton: the host owns the service instances and
// hands out borrowed pointers via this struct.
//
// PR 5 fills: panels / menus / commands / theme / reflection / editContext.
// Future PRs fill the remaining slots (nullptr until then):
//   layout (PR 5b) / input (PR 7b) / tools (PR 8/9) /
//   documents (PR 6c) / projectSession (PR 6c)
//
// Optional-slot rule (spec §5.1): a nullptr optional slot that gets accessed
// returns Result Err with the service name — no silent skip.

#include "engine/ui/editor_framework/editor_command_context.h"
#include "engine/ui/editor_framework/editor_project_session.h"

#include <cstdint>

namespace duct::imgui_theme {
class EditorThemeRuntimeStore;
} // namespace duct::imgui_theme

namespace duct::editor_framework {

class EditorReflectionContext;
struct EditContext;
class EditorPanelRegistry;
class EditorMenuRegistry;
class EditorCommandRegistry;
class EditorLayoutManager;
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
    // Required in PR 5 (nullptr = init failure):
    imgui_theme::EditorThemeRuntimeStore* theme = nullptr;
    EditorReflectionContext* reflection = nullptr;
    EditContext* editContext = nullptr;

    // PR 5 fills:
    EditorPanelRegistry* panels = nullptr;
    EditorMenuRegistry* menus = nullptr;
    EditorCommandRegistry* commands = nullptr;

    // Optional future slots (nullptr until their PR lands):
    EditorLayoutManager* layout = nullptr;          // PR 5b
    EditorInputSystem* input = nullptr;             // PR 7b (duct::editor_framework)
    duct::editor::EditorToolManager* tools = nullptr;       // PR 8/9
    EditorDocumentRegistry* documents = nullptr;            // PR 6c
    duct::editor::EditorProjectSession* projectSession = nullptr;    // PR 6c
};

/// Context passed to IEditorPanel::Draw. Carries borrowed services + the
/// per-frame viewport texture (for the Viewport panel). Runtime bag, not a
/// persistent contract.
struct EditorPanelContext {
    EditorServices* services = nullptr;
    std::uint64_t viewportTextureRaw = 0;  // EditorTextureId::Raw() — 0 if none
    bool viewportTextureAvailable = false;
};

} // namespace duct::editor_framework
