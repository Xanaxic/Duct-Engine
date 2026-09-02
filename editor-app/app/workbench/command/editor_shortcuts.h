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
    CancelGesture,
};

struct EditorShortcutDecision {
    app::EventRouteResult route = app::EventRouteResult::PassThrough;
    EditorShortcutAction action = EditorShortcutAction::None;
};

[[nodiscard]] auto
ResolveEditorShortcut(const platform::Event& event, bool wantTextInput, bool canSave, bool canUndo,
                      bool canRedo, bool canDelete = false, bool hasActiveGesture = false) noexcept
    -> EditorShortcutDecision;

} // namespace duct::editor
