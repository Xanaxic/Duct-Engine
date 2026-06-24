#include "input.h"

#include <algorithm>
#include <cstring>

namespace duct::platform {

// ── Input ──────────────────────────────────────────────────────────

Input::Input() {
    keysDown_.fill(false);
    keysPressed_.fill(false);
    keysReleased_.fill(false);
    mouseButtonsDown_.fill(false);
    mouseButtonsPrev_.fill(false);
    mouseButtonsPressed_.fill(false);
    mouseButtonsReleased_.fill(false);
}

void Input::BeginFrame() {
    keysPressed_.fill(false);
    keysReleased_.fill(false);
    mouseDeltaX_ = 0.0f;
    mouseDeltaY_ = 0.0f;
    // PI-1: clear wheel accumulator at frame start.
    wheelDeltaX_ = 0.0f;
    wheelDeltaY_ = 0.0f;
    // PI-2: compute mouse button edge state for this frame.
    for (std::uint8_t i = 0; i < kMouseButtonCount; ++i) {
        mouseButtonsPressed_[i] = mouseButtonsDown_[i] && !mouseButtonsPrev_[i];
        mouseButtonsReleased_[i] = !mouseButtonsDown_[i] && mouseButtonsPrev_[i];
        mouseButtonsPrev_[i] = mouseButtonsDown_[i];
    }
}

void Input::ApplyEvent(const Event& event) {
    switch (event.type) {
    case EventType::KeyDown: {
        auto idx = KeyIndex(static_cast<KeyCode>(event.data.key.key));
        if (idx >= 0 && idx < kKeyRange) {
            if (!keysDown_[static_cast<std::size_t>(idx)]) {
                keysPressed_[static_cast<std::size_t>(idx)] = true;
            }
            keysDown_[static_cast<std::size_t>(idx)] = true;
        }
        // PI-2: track the latest modifier bitmask from key events.
        modifierMask_ = event.data.key.mods;
        break;
    }
    case EventType::KeyUp: {
        auto idx = KeyIndex(static_cast<KeyCode>(event.data.key.key));
        if (idx >= 0 && idx < kKeyRange) {
            keysDown_[static_cast<std::size_t>(idx)] = false;
            keysReleased_[static_cast<std::size_t>(idx)] = true;
        }
        // PI-2: track the latest modifier bitmask from key events.
        modifierMask_ = event.data.key.mods;
        break;
    }
    case EventType::MouseMove:
        mouseX_ = event.data.mouseMove.x;
        mouseY_ = event.data.mouseMove.y;
        mouseDeltaX_ += event.data.mouseMove.dx;
        mouseDeltaY_ += event.data.mouseMove.dy;
        break;
    case EventType::MouseButtonDown: {
        auto btn = event.data.mouseButton.button;
        if (btn > 0 && btn < kMouseButtonCount) {
            mouseButtonsDown_[btn] = true;
        }
        break;
    }
    case EventType::MouseButtonUp: {
        auto btn = event.data.mouseButton.button;
        if (btn > 0 && btn < kMouseButtonCount) {
            mouseButtonsDown_[btn] = false;
        }
        break;
    }
    case EventType::MouseWheel:
        // PI-1: accumulate wheel delta per frame.
        wheelDeltaX_ += event.data.mouseWheel.dx;
        wheelDeltaY_ += event.data.mouseWheel.dy;
        break;
    default:
        break;
    }
}

bool Input::IsKeyDown(KeyCode key) const {
    auto idx = KeyIndex(key);
    if (idx < 0 || idx >= kKeyRange)
        return false;
    return keysDown_[static_cast<std::size_t>(idx)];
}

bool Input::WasKeyPressed(KeyCode key) const {
    auto idx = KeyIndex(key);
    if (idx < 0 || idx >= kKeyRange)
        return false;
    return keysPressed_[static_cast<std::size_t>(idx)];
}

bool Input::WasKeyReleased(KeyCode key) const {
    auto idx = KeyIndex(key);
    if (idx < 0 || idx >= kKeyRange)
        return false;
    return keysReleased_[static_cast<std::size_t>(idx)];
}

auto Input::GetMousePosition() const -> std::pair<float, float> {
    return {mouseX_, mouseY_};
}

auto Input::GetMouseDelta() const -> std::pair<float, float> {
    return {mouseDeltaX_, mouseDeltaY_};
}

bool Input::IsMouseButtonDown(MouseButton button) const {
    auto idx = static_cast<std::uint8_t>(button);
    if (idx == 0 || idx >= kMouseButtonCount)
        return false;
    return mouseButtonsDown_[idx];
}

auto Input::GetMouseWheelDelta() const -> std::pair<float, float> {
    return {wheelDeltaX_, wheelDeltaY_};
}

bool Input::IsCtrlDown() const noexcept {
    // SDL_KMOD_CTRL = LCTRL(0x40) | RCTRL(0x80) = 0xC0
    return (modifierMask_ & 0x00C0u) != 0;
}

bool Input::IsShiftDown() const noexcept {
    // SDL_KMOD_SHIFT = LSHIFT(0x01) | RSHIFT(0x02) = 0x03
    return (modifierMask_ & 0x0003u) != 0;
}

bool Input::IsAltDown() const noexcept {
    // SDL_KMOD_ALT = LALT(0x100) | RALT(0x200) = 0x300
    return (modifierMask_ & 0x0300u) != 0;
}

bool Input::IsGuiDown() const noexcept {
    // SDL_KMOD_GUI = LGUI(0x400) | RGUI(0x800) = 0xC00
    return (modifierMask_ & 0x0C00u) != 0;
}

auto Input::GetModifierMask() const noexcept -> std::uint16_t {
    return modifierMask_;
}

bool Input::WasMouseButtonPressed(MouseButton button) const noexcept {
    auto idx = static_cast<std::uint8_t>(button);
    if (idx == 0 || idx >= kMouseButtonCount)
        return false;
    return mouseButtonsPressed_[idx];
}

bool Input::WasMouseButtonReleased(MouseButton button) const noexcept {
    auto idx = static_cast<std::uint8_t>(button);
    if (idx == 0 || idx >= kMouseButtonCount)
        return false;
    return mouseButtonsReleased_[idx];
}

std::int32_t Input::KeyIndex(KeyCode key) noexcept {
    auto val = static_cast<std::int32_t>(key);
    // SDL keycodes with the scancode mask (0x40000000) are remapped
    // into the upper range of our array to avoid huge gaps.
    if (val & 0x40000000) {
        // Strip the mask and offset into upper range [256, 511]
        auto stripped = val & ~0x40000000;
        if (stripped < 256) {
            return 256 + stripped;
        }
        return -1; // Out of range
    }
    // Low-range keycodes (Unicode values like 'a'=0x61) used directly
    if (val >= 0 && val < 256) {
        return val;
    }
    return -1;
}

} // namespace duct::platform
