#include "editor_shortcuts.h"

#include "engine/platform/input.h"

namespace duct::editor {

namespace {

[[nodiscard]] auto IsUndoShortcut(const platform::Event& event) noexcept -> bool {
    return event.type == platform::EventType::KeyDown &&
           static_cast<platform::KeyCode>(event.data.key.key) == platform::KeyCode::Z &&
           event.data.key.modifiers.Has(platform::KeyModifier::Ctrl);
}

[[nodiscard]] auto IsSaveShortcut(const platform::Event& event) noexcept -> bool {
    return event.type == platform::EventType::KeyDown &&
           static_cast<platform::KeyCode>(event.data.key.key) == platform::KeyCode::S &&
           event.data.key.modifiers.Has(platform::KeyModifier::Ctrl);
}

[[nodiscard]] auto IsRedoShortcut(const platform::Event& event) noexcept -> bool {
    return event.type == platform::EventType::KeyDown &&
           static_cast<platform::KeyCode>(event.data.key.key) == platform::KeyCode::Y &&
           event.data.key.modifiers.Has(platform::KeyModifier::Ctrl);
}

[[nodiscard]] auto IsEscapeShortcut(const platform::Event& event) noexcept -> bool {
    return event.type == platform::EventType::KeyDown &&
           static_cast<platform::KeyCode>(event.data.key.key) == platform::KeyCode::Escape;
}

[[nodiscard]] auto IsDeleteShortcut(const platform::Event& event) noexcept -> bool {
    return event.type == platform::EventType::KeyDown &&
           static_cast<platform::KeyCode>(event.data.key.key) == platform::KeyCode::Delete &&
           event.data.key.modifiers.bits == 0;
}

} // namespace

auto ResolveEditorShortcut(const platform::Event& event, bool wantCaptureKeyboard, bool canSave,
                           bool canUndo, bool canRedo, bool canDelete) noexcept
    -> EditorShortcutDecision {
    using ET = platform::EventType;
    using ER = app::EventRouteResult;

    switch (event.type) {
    case ET::KeyDown:
    case ET::KeyUp:
    case ET::TextInput:
        if (wantCaptureKeyboard) {
            return EditorShortcutDecision{.route = ER::Consumed};
        }
        break;
    default:
        return {};
    }

    if (IsSaveShortcut(event)) {
        if (event.data.key.repeat || !canSave) {
            return EditorShortcutDecision{.route = ER::Consumed};
        }
        return EditorShortcutDecision{.route = ER::Consumed, .action = EditorShortcutAction::Save};
    }
    if (IsUndoShortcut(event)) {
        if (event.data.key.repeat || !canUndo) {
            return EditorShortcutDecision{.route = ER::Consumed};
        }
        return EditorShortcutDecision{.route = ER::Consumed, .action = EditorShortcutAction::Undo};
    }
    if (IsRedoShortcut(event)) {
        if (event.data.key.repeat || !canRedo) {
            return EditorShortcutDecision{.route = ER::Consumed};
        }
        return EditorShortcutDecision{.route = ER::Consumed, .action = EditorShortcutAction::Redo};
    }
    if (IsDeleteShortcut(event)) {
        if (event.data.key.repeat || !canDelete) {
            return EditorShortcutDecision{.route = ER::Consumed};
        }
        return EditorShortcutDecision{.route = ER::Consumed,
                                      .action = EditorShortcutAction::Delete};
    }
    if (IsEscapeShortcut(event)) {
        return EditorShortcutDecision{.route = ER::Consumed};
    }

    return {};
}

} // namespace duct::editor
