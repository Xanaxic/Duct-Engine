#include "editor_shortcuts.h"

#include "engine/platform/input.h"

#include <cstdint>

namespace duct::editor {

namespace {

// Event::KeyData::mods currently carries SDL3 SDL_KMOD_* bits through the
// platform layer. Keep the constants named here until platform grows a first-
// class modifier enum; shortcuts must not depend on unnamed bit literals.
enum : std::uint16_t {
    kSdlKmodLCtrl = 0x0040,
    kSdlKmodRCtrl = 0x0080,
};

[[nodiscard]] auto HasCtrlModifier(std::uint16_t mods) noexcept -> bool {
    return (mods & (kSdlKmodLCtrl | kSdlKmodRCtrl)) != 0;
}

[[nodiscard]] auto IsUndoShortcut(const platform::Event& event) noexcept -> bool {
    return event.type == platform::EventType::KeyDown &&
           static_cast<platform::KeyCode>(event.data.key.key) == platform::KeyCode::Z &&
           HasCtrlModifier(event.data.key.mods);
}

[[nodiscard]] auto IsSaveShortcut(const platform::Event& event) noexcept -> bool {
    return event.type == platform::EventType::KeyDown &&
           static_cast<platform::KeyCode>(event.data.key.key) == platform::KeyCode::S &&
           HasCtrlModifier(event.data.key.mods);
}

[[nodiscard]] auto IsRedoShortcut(const platform::Event& event) noexcept -> bool {
    return event.type == platform::EventType::KeyDown &&
           static_cast<platform::KeyCode>(event.data.key.key) == platform::KeyCode::Y &&
           HasCtrlModifier(event.data.key.mods);
}

[[nodiscard]] auto IsEscapeShortcut(const platform::Event& event) noexcept -> bool {
    return event.type == platform::EventType::KeyDown &&
           static_cast<platform::KeyCode>(event.data.key.key) == platform::KeyCode::Escape;
}

} // namespace

auto ResolveEditorShortcut(const platform::Event& event, bool wantCaptureKeyboard, bool canSave,
                           bool canUndo, bool canRedo) noexcept -> EditorShortcutDecision {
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
    if (IsEscapeShortcut(event)) {
        return EditorShortcutDecision{.route = ER::Consumed};
    }

    return {};
}

} // namespace duct::editor
