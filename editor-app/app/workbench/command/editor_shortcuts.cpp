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

auto ResolveEditorShortcut(const platform::Event& event, bool wantTextInput, bool canSave,
                           bool canUndo, bool canRedo, bool canDelete,
                           bool hasActiveGesture) noexcept -> EditorShortcutDecision {
    using ET = platform::EventType;
    using ER = app::EventRouteResult;

    switch (event.type) {
    case ET::KeyDown:
    case ET::KeyUp:
    case ET::TextInput:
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
        if (event.data.key.repeat || (!canUndo && !hasActiveGesture)) {
            return EditorShortcutDecision{.route = ER::Consumed};
        }
        return EditorShortcutDecision{.route = ER::Consumed, .action = EditorShortcutAction::Undo};
    }
    if (IsRedoShortcut(event)) {
        if (event.data.key.repeat || (!canRedo && !hasActiveGesture)) {
            return EditorShortcutDecision{.route = ER::Consumed};
        }
        return EditorShortcutDecision{.route = ER::Consumed, .action = EditorShortcutAction::Redo};
    }

    if (wantTextInput) {
        return EditorShortcutDecision{.route = ER::Consumed};
    }

    if (IsDeleteShortcut(event)) {
        if (event.data.key.repeat || !canDelete) {
            return EditorShortcutDecision{.route = ER::Consumed};
        }
        return EditorShortcutDecision{.route = ER::Consumed,
                                      .action = EditorShortcutAction::Delete};
    }
    if (IsEscapeShortcut(event)) {
        return EditorShortcutDecision{.route = ER::Consumed,
                                      .action = EditorShortcutAction::CancelGesture};
    }

    return {};
}

} // namespace duct::editor
