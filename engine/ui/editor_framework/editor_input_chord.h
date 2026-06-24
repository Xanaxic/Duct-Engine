#pragma once

// Editor InputChord (PR 7a PI-3) — the data contract for editor shortcuts /
// action bindings. A chord describes a trigger (key or mouse button or axis)
// plus optional modifier requirements and an optional held-mouse-button gate.
//
// This is the framework-layer data structure; PR 7b's EditorBindingRegistry
// binds chords to actions. The text format (FormatChord/ParseChord) is the
// round-trip contract for future keymap.json (PR 7b seam; §12.7 deferred IO).

#include "engine/core/error/result.h"
#include "engine/platform/event.h"
#include "engine/platform/input.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace duct::editor_framework {

/// What kind of input triggers this chord.
enum class InputTriggerKind : std::uint8_t {
    Key,          // a keyboard key (KeyCode)
    MouseButton,  // a mouse button (MouseButton)
    Axis,         // a continuous axis (mouse wheel)
};

/// Which axis an Axis-triggered chord reads.
enum class InputAxisSource : std::uint8_t {
    MouseWheelY,  // vertical wheel (typical scroll)
    MouseWheelX,  // horizontal wheel (trackpad / tilt)
};

/// Modifier flags required for a chord to fire. These are platform-independent
/// (not raw SDL KMOD values); the editor layer maps platform modifiers to
/// these flags.
enum class EditorModifierFlag : std::uint8_t {
    None   = 0,
    Ctrl   = 1 << 0,
    Shift  = 1 << 1,
    Alt    = 1 << 2,
    Gui    = 1 << 3,  // Cmd on macOS, Win on Windows
};

[[nodiscard]] constexpr auto operator|(EditorModifierFlag a, EditorModifierFlag b) noexcept
    -> EditorModifierFlag {
    return static_cast<EditorModifierFlag>(static_cast<std::uint8_t>(a) |
                                           static_cast<std::uint8_t>(b));
}

[[nodiscard]] constexpr auto operator&(EditorModifierFlag a, EditorModifierFlag b) noexcept
    -> EditorModifierFlag {
    return static_cast<EditorModifierFlag>(static_cast<std::uint8_t>(a) &
                                           static_cast<std::uint8_t>(b));
}

/// A chord: trigger + required modifiers + optional held-mouse-button gate.
struct InputChord {
    InputTriggerKind kind = InputTriggerKind::Key;
    // For kind == Key: the KeyCode. For kind == MouseButton: the MouseButton
    // (stored as uint8 for unified storage). For kind == Axis: unused (see
    // axisSource).
    platform::KeyCode key = platform::KeyCode::Unknown;
    platform::MouseButton mouseButton = platform::MouseButton::Left;
    InputAxisSource axisSource = InputAxisSource::MouseWheelY;
    EditorModifierFlag modifiers = EditorModifierFlag::None;
    // Optional: require this mouse button to be held when the trigger fires
    // (e.g. RMB+Shift for speed boost: trigger=Shift, heldMouseButton=Right).
    // MouseButton::Left (=0 sentinel? no, Left=1) — use 0 to mean "no gate".
    // Since MouseButton starts at 1, we use an optional-like bool.
    bool hasHeldMouseButton = false;
    platform::MouseButton heldMouseButton = platform::MouseButton::Left;

    bool operator==(const InputChord&) const = default;
};

/// Format a chord to its text representation (e.g. "Ctrl+S", "Shift+MouseRight",
/// "WheelY", "RMB+Shift"). Returns Err if the chord is malformed.
[[nodiscard]] auto FormatChord(const InputChord& chord) -> Result<std::string>;

/// Parse a chord from its text representation. Returns Err on unknown key
/// names, malformed syntax, or empty input. The format is:
///   [modifiers+]trigger      (e.g. "Ctrl+S", "Shift+MouseRight")
///   [MouseButtonGate+]mods+trigger  (e.g. "RMB+Shift" — RMB is the held gate)
/// Modifiers: Ctrl, Shift, Alt, Gui/Cmd/Win.
/// Keys: single letter (A-Z, 0-9), F1-F12, Return, Escape, Space, Tab, etc.
/// Mouse: MouseLeft, MouseMiddle, MouseRight, MouseX1, MouseX2.
/// Axis: WheelY, WheelX.
[[nodiscard]] auto ParseChord(std::string_view text) -> Result<InputChord>;

} // namespace duct::editor_framework
