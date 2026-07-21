#include "input.h"

#include <algorithm>
#include <cstring>

namespace duct::platform {

Input::Input() {
    keysDown_.fill(false);
    keysPressed_.fill(false);
    keysReleased_.fill(false);
    mouseButtonsDown_.fill(false);
    mouseButtonsPressed_.fill(false);
    mouseButtonsReleased_.fill(false);
}

void Input::BeginFrame() {
    keysPressed_.fill(false);
    keysReleased_.fill(false);
    mouseDeltaX_ = 0.0f;
    mouseDeltaY_ = 0.0f;
    wheelDeltaX_ = 0.0f;
    wheelDeltaY_ = 0.0f;
    mouseButtonsPressed_.fill(false);
    mouseButtonsReleased_.fill(false);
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
        modifiers_ = event.data.key.modifiers;
        modifierMask_ = event.data.key.mods;
        break;
    }
    case EventType::KeyUp: {
        auto idx = KeyIndex(static_cast<KeyCode>(event.data.key.key));
        if (idx >= 0 && idx < kKeyRange) {
            keysDown_[static_cast<std::size_t>(idx)] = false;
            keysReleased_[static_cast<std::size_t>(idx)] = true;
        }
        modifiers_ = event.data.key.modifiers;
        modifierMask_ = event.data.key.mods;
        break;
    }
    case EventType::MouseMove:
        if (event.data.mouseMove.position.hasLocal) {
            mouseX_ = event.data.mouseMove.position.local.x;
            mouseY_ = event.data.mouseMove.position.local.y;
        }
        mouseDeltaX_ += event.data.mouseMove.dx;
        mouseDeltaY_ += event.data.mouseMove.dy;
        break;
    case EventType::MouseButtonDown: {
        if (event.data.mouseButton.position.hasLocal) {
            mouseX_ = event.data.mouseButton.position.local.x;
            mouseY_ = event.data.mouseButton.position.local.y;
        }
        auto btn = event.data.mouseButton.button;
        if (btn > 0 && btn < kMouseButtonCount) {
            if (!mouseButtonsDown_[btn]) {
                mouseButtonsPressed_[btn] = true;
            }
            mouseButtonsDown_[btn] = true;
        }
        break;
    }
    case EventType::MouseButtonUp: {
        if (event.data.mouseButton.position.hasLocal) {
            mouseX_ = event.data.mouseButton.position.local.x;
            mouseY_ = event.data.mouseButton.position.local.y;
        }
        auto btn = event.data.mouseButton.button;
        if (btn > 0 && btn < kMouseButtonCount) {
            if (mouseButtonsDown_[btn]) {
                mouseButtonsReleased_[btn] = true;
            }
            mouseButtonsDown_[btn] = false;
        }
        break;
    }
    case EventType::MouseWheel:
        wheelDeltaX_ += event.data.mouseWheel.dx;
        wheelDeltaY_ += event.data.mouseWheel.dy;
        break;
    default:
        break;
    }
}

void Input::ReleaseAllForFocusLoss() noexcept {
    for (std::size_t index = 0; index < keysDown_.size(); ++index) {
        if (keysDown_[index]) {
            keysDown_[index] = false;
            keysReleased_[index] = true;
        }
    }
    for (std::size_t index = 1; index < mouseButtonsDown_.size(); ++index) {
        if (mouseButtonsDown_[index]) {
            mouseButtonsDown_[index] = false;
            mouseButtonsReleased_[index] = true;
        }
    }
    modifiers_ = {};
    modifierMask_ = 0;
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
    return modifiers_.Has(KeyModifier::Ctrl);
}

bool Input::IsShiftDown() const noexcept {
    return modifiers_.Has(KeyModifier::Shift);
}

bool Input::IsAltDown() const noexcept {
    return modifiers_.Has(KeyModifier::Alt);
}

bool Input::IsGuiDown() const noexcept {
    return modifiers_.Has(KeyModifier::Gui);
}

auto Input::GetModifiers() const noexcept -> KeyModifierFlags {
    return modifiers_;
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
    if (key == KeyCode::Unknown) {
        return -1;
    }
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
    if (val > 0 && val < 256) {
        return val;
    }
    return -1;
}

} // namespace duct::platform
