#pragma once

#include "engine/application/render_path.h"
#include "engine/platform/event.h"

namespace duct::editor {

enum class EditorShortcutAction {
    None,
    Save,
    Undo,
    Redo,
    Delete,
};

struct EditorShortcutDecision {
    app::EventRouteResult route = app::EventRouteResult::PassThrough;
    EditorShortcutAction action = EditorShortcutAction::None;
};

[[nodiscard]] auto ResolveEditorShortcut(const platform::Event& event, bool wantCaptureKeyboard,
                                         bool canSave, bool canUndo, bool canRedo,
                                         bool canDelete = false) noexcept -> EditorShortcutDecision;

} // namespace duct::editor
