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
}

void Input::BeginFrame() {
    keysPressed_.fill(false);
    keysReleased_.fill(false);
    mouseDeltaX_ = 0.0f;
    mouseDeltaY_ = 0.0f;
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
        break;
    }
    case EventType::KeyUp: {
        auto idx = KeyIndex(static_cast<KeyCode>(event.data.key.key));
        if (idx >= 0 && idx < kKeyRange) {
            keysDown_[static_cast<std::size_t>(idx)] = false;
            keysReleased_[static_cast<std::size_t>(idx)] = true;
        }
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
