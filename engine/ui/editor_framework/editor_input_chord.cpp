#include "engine/ui/editor_framework/editor_input_chord.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <cctype>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace duct::editor_framework {

namespace {

[[nodiscard]] auto Trim(std::string_view s) -> std::string_view {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) {
        s.remove_prefix(1);
    }
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) {
        s.remove_suffix(1);
    }
    return s;
}

[[nodiscard]] auto ToLower(std::string_view s) -> std::string {
    std::string out{s};
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

[[nodiscard]] auto ModifierToString(ModifierFlag m) -> std::string_view {
    switch (m) {
    case ModifierFlag::Ctrl:
        return "Ctrl";
    case ModifierFlag::Shift:
        return "Shift";
    case ModifierFlag::Alt:
        return "Alt";
    case ModifierFlag::Gui:
        return "Gui";
    default:
        return {};
    }
}

[[nodiscard]] auto ParseModifier(std::string_view name) -> std::optional<ModifierFlag> {
    const auto lower = ToLower(name);
    if (lower == "ctrl" || lower == "control")
        return ModifierFlag::Ctrl;
    if (lower == "shift")
        return ModifierFlag::Shift;
    if (lower == "alt" || lower == "option")
        return ModifierFlag::Alt;
    if (lower == "gui" || lower == "cmd" || lower == "win" || lower == "command")
        return ModifierFlag::Gui;
    return std::nullopt;
}

[[nodiscard]] auto KeyToString(platform::KeyCode key) -> std::string {
    switch (key) {
    case platform::KeyCode::Return:
        return "Return";
    case platform::KeyCode::Escape:
        return "Escape";
    case platform::KeyCode::Backspace:
        return "Backspace";
    case platform::KeyCode::Tab:
        return "Tab";
    case platform::KeyCode::Space:
        return "Space";
    case platform::KeyCode::Delete:
        return "Delete";
    case platform::KeyCode::Home:
        return "Home";
    case platform::KeyCode::Comma:
        return ",";
    case platform::KeyCode::Slash:
        return "/";
    case platform::KeyCode::LShift:
        return "LShift";
    case platform::KeyCode::RShift:
        return "RShift";
    case platform::KeyCode::LCtrl:
        return "LCtrl";
    case platform::KeyCode::RCtrl:
        return "RCtrl";
    case platform::KeyCode::LAlt:
        return "LAlt";
    case platform::KeyCode::RAlt:
        return "RAlt";
    default:
        break;
    }
    // Letters and digits: use the character directly.
    const auto val = static_cast<std::int32_t>(key);
    if (val >= 'a' && val <= 'z') {
        return std::string(1, static_cast<char>(std::toupper(val)));
    }
    if (val >= '0' && val <= '9') {
        return std::string(1, static_cast<char>(val));
    }
    // Function keys.
    switch (key) {
    case platform::KeyCode::F1:
        return "F1";
    case platform::KeyCode::F2:
        return "F2";
    case platform::KeyCode::F3:
        return "F3";
    case platform::KeyCode::F4:
        return "F4";
    case platform::KeyCode::F5:
        return "F5";
    case platform::KeyCode::F6:
        return "F6";
    case platform::KeyCode::F7:
        return "F7";
    case platform::KeyCode::F8:
        return "F8";
    case platform::KeyCode::F9:
        return "F9";
    case platform::KeyCode::F10:
        return "F10";
    case platform::KeyCode::F11:
        return "F11";
    case platform::KeyCode::F12:
        return "F12";
    case platform::KeyCode::Left:
        return "Left";
    case platform::KeyCode::Right:
        return "Right";
    case platform::KeyCode::Up:
        return "Up";
    case platform::KeyCode::Down:
        return "Down";
    default:
        break;
    }
    return {};
}

[[nodiscard]] auto ParseKey(std::string_view name) -> std::optional<platform::KeyCode> {
    const auto lower = ToLower(name);
    if (lower == "return" || lower == "enter")
        return platform::KeyCode::Return;
    if (lower == "escape")
        return platform::KeyCode::Escape;
    if (lower == "backspace")
        return platform::KeyCode::Backspace;
    if (lower == "tab")
        return platform::KeyCode::Tab;
    if (lower == "space")
        return platform::KeyCode::Space;
    if (lower == "delete")
        return platform::KeyCode::Delete;
    if (lower == "home")
        return platform::KeyCode::Home;
    if (lower == ",")
        return platform::KeyCode::Comma;
    if (lower == "/")
        return platform::KeyCode::Slash;
    if (lower == "lshift")
        return platform::KeyCode::LShift;
    if (lower == "rshift")
        return platform::KeyCode::RShift;
    if (lower == "lctrl")
        return platform::KeyCode::LCtrl;
    if (lower == "rctrl")
        return platform::KeyCode::RCtrl;
    if (lower == "lalt")
        return platform::KeyCode::LAlt;
    if (lower == "ralt")
        return platform::KeyCode::RAlt;
    if (lower == "left")
        return platform::KeyCode::Left;
    if (lower == "right")
        return platform::KeyCode::Right;
    if (lower == "up")
        return platform::KeyCode::Up;
    if (lower == "down")
        return platform::KeyCode::Down;
    if (lower == "f1")
        return platform::KeyCode::F1;
    if (lower == "f2")
        return platform::KeyCode::F2;
    if (lower == "f3")
        return platform::KeyCode::F3;
    if (lower == "f4")
        return platform::KeyCode::F4;
    if (lower == "f5")
        return platform::KeyCode::F5;
    if (lower == "f6")
        return platform::KeyCode::F6;
    if (lower == "f7")
        return platform::KeyCode::F7;
    if (lower == "f8")
        return platform::KeyCode::F8;
    if (lower == "f9")
        return platform::KeyCode::F9;
    if (lower == "f10")
        return platform::KeyCode::F10;
    if (lower == "f11")
        return platform::KeyCode::F11;
    if (lower == "f12")
        return platform::KeyCode::F12;
    // Single char: letter or digit.
    if (name.size() == 1) {
        const char c = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
        if (c >= 'A' && c <= 'Z') {
            // KeyCode letters are lowercase Unicode.
            return static_cast<platform::KeyCode>(static_cast<std::int32_t>(std::tolower(c)));
        }
        if (c >= '0' && c <= '9') {
            return static_cast<platform::KeyCode>(static_cast<std::int32_t>(c));
        }
    }
    return std::nullopt;
}

[[nodiscard]] auto MouseButtonToString(platform::MouseButton btn) -> std::string_view {
    switch (btn) {
    case platform::MouseButton::Left:
        return "MouseLeft";
    case platform::MouseButton::Middle:
        return "MouseMiddle";
    case platform::MouseButton::Right:
        return "MouseRight";
    case platform::MouseButton::X1:
        return "MouseX1";
    case platform::MouseButton::X2:
        return "MouseX2";
    }
    return {};
}

[[nodiscard]] auto ParseMouseButton(std::string_view name) -> std::optional<platform::MouseButton> {
    const auto lower = ToLower(name);
    if (lower == "mouseleft" || lower == "lmb")
        return platform::MouseButton::Left;
    if (lower == "mousemiddle" || lower == "mmb")
        return platform::MouseButton::Middle;
    if (lower == "mouseright" || lower == "rmb")
        return platform::MouseButton::Right;
    if (lower == "mousex1")
        return platform::MouseButton::X1;
    if (lower == "mousex2")
        return platform::MouseButton::X2;
    return std::nullopt;
}

[[nodiscard]] auto ParseAxis(std::string_view name) -> std::optional<InputAxisSource> {
    const auto lower = ToLower(name);
    if (lower == "wheely" || lower == "wheel")
        return InputAxisSource::MouseWheelY;
    if (lower == "wheelx")
        return InputAxisSource::MouseWheelX;
    return std::nullopt;
}

} // namespace

auto FormatChord(const InputChord& chord) -> Result<std::string> {
    std::ostringstream out;

    // Held mouse button gate (prefix).
    if (chord.hasHeldMouseButton) {
        out << MouseButtonToString(chord.heldMouseButton) << "+";
    }

    // Modifiers (in a fixed order for stable output).
    const auto m = chord.modifiers;
    if (static_cast<std::uint8_t>(m & ModifierFlag::Ctrl) != 0)
        out << ModifierToString(ModifierFlag::Ctrl) << "+";
    if (static_cast<std::uint8_t>(m & ModifierFlag::Shift) != 0)
        out << ModifierToString(ModifierFlag::Shift) << "+";
    if (static_cast<std::uint8_t>(m & ModifierFlag::Alt) != 0)
        out << ModifierToString(ModifierFlag::Alt) << "+";
    if (static_cast<std::uint8_t>(m & ModifierFlag::Gui) != 0)
        out << ModifierToString(ModifierFlag::Gui) << "+";

    // Trigger.
    switch (chord.kind) {
    case InputTriggerKind::Key:
        out << KeyToString(chord.key);
        break;
    case InputTriggerKind::MouseButton:
        out << MouseButtonToString(chord.mouseButton);
        break;
    case InputTriggerKind::Axis:
        out << (chord.axisSource == InputAxisSource::MouseWheelX ? "WheelX" : "WheelY");
        break;
    }

    const auto result = out.str();
    if (result.empty() || result.back() == '+') {
        return Result<std::string>::Err(ErrorCode::InvalidData,
                                        "FormatChord: chord has no valid trigger",
                                        duct::ErrorSubsystem::Editor);
    }
    return Result<std::string>::Ok(result);
}

auto ParseChord(std::string_view text) -> Result<InputChord> {
    const auto trimmed = Trim(text);
    if (trimmed.empty()) {
        return Result<InputChord>::Err(ErrorCode::InvalidData, "ParseChord: empty input",
                                       duct::ErrorSubsystem::Editor);
    }

    InputChord chord{};
    ModifierFlag mods = ModifierFlag::None;

    // Split by '+'. The last segment is the trigger; earlier segments are
    // modifiers or a held-mouse-button gate.
    std::vector<std::string_view> segments;
    std::size_t start = 0;
    for (std::size_t i = 0; i <= trimmed.size(); ++i) {
        if (i == trimmed.size() || trimmed[i] == '+') {
            if (i > start) {
                segments.push_back(trimmed.substr(start, i - start));
            }
            start = i + 1;
        }
    }

    if (segments.empty()) {
        return Result<InputChord>::Err(ErrorCode::InvalidData, "ParseChord: no segments found",
                                       duct::ErrorSubsystem::Editor);
    }

    const auto& triggerSeg = segments.back();
    const auto triggerLower = ToLower(triggerSeg);

    // Try to identify the trigger type.
    if (auto axis = ParseAxis(triggerSeg); axis.has_value()) {
        chord.kind = InputTriggerKind::Axis;
        chord.axisSource = *axis;
    } else if (auto mb = ParseMouseButton(triggerSeg); mb.has_value()) {
        chord.kind = InputTriggerKind::MouseButton;
        chord.mouseButton = *mb;
    } else if (auto key = ParseKey(triggerSeg); key.has_value()) {
        chord.kind = InputTriggerKind::Key;
        chord.key = *key;
    } else {
        return Result<InputChord>::Err(
            ErrorCode::InvalidData, "ParseChord: unknown trigger '" + std::string(triggerSeg) + "'",
            duct::ErrorSubsystem::Editor);
    }

    // Process modifier/gate segments (all but the last).
    bool foundHeldGate = false;
    for (std::size_t i = 0; i + 1 < segments.size(); ++i) {
        const auto& seg = segments[i];
        if (auto mod = ParseModifier(seg); mod.has_value()) {
            mods = mods | *mod;
            continue;
        }
        // If it's a mouse button and we haven't found a gate yet, treat it
        // as the held-mouse-button gate.
        if (!foundHeldGate) {
            if (auto mb = ParseMouseButton(seg); mb.has_value()) {
                chord.hasHeldMouseButton = true;
                chord.heldMouseButton = *mb;
                foundHeldGate = true;
                continue;
            }
        }
        return Result<InputChord>::Err(
            ErrorCode::InvalidData, "ParseChord: unknown modifier/gate '" + std::string(seg) + "'",
            duct::ErrorSubsystem::Editor);
    }

    chord.modifiers = mods;
    return Result<InputChord>::Ok(std::move(chord));
}

} // namespace duct::editor_framework
