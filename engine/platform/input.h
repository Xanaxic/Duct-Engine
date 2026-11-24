#pragma once

#include "engine/platform/event.h"

#include <array>
#include <cstdint>
#include <utility>

namespace duct::platform {

// KeyCode values match SDL3 SDLK_* constants exactly.
// This allows trivial conversion: static_cast<KeyCode>(sdlEvent.key.key).
enum class KeyCode : std::int32_t {
    Unknown = 0x00000000,

    // Common control keys
    Return = 0x0000000D,
    Escape = 0x0000001B,
    Backspace = 0x00000008,
    Tab = 0x00000009,
    Space = 0x00000020,
    Comma = 0x0000002C,
    Slash = 0x0000002F,
    Delete = 0x0000007F,

    // Letters A-Z (lowercase Unicode values, matching SDLK_A through SDLK_Z)
    A = 0x00000061,
    B = 0x00000062,
    C = 0x00000063,
    D = 0x00000064,
    E = 0x00000065,
    F = 0x00000066,
    G = 0x00000067,
    H = 0x00000068,
    I = 0x00000069,
    J = 0x0000006A,
    K = 0x0000006B,
    L = 0x0000006C,
    M = 0x0000006D,
    N = 0x0000006E,
    O = 0x0000006F,
    P = 0x00000070,
    Q = 0x00000071,
    R = 0x00000072,
    S = 0x00000073,
    T = 0x00000074,
    U = 0x00000075,
    V = 0x00000076,
    W = 0x00000077,
    X = 0x00000078,
    Y = 0x00000079,
    Z = 0x0000007A,

    // Digits 0-9
    D0 = 0x00000030,
    D1 = 0x00000031,
    D2 = 0x00000032,
    D3 = 0x00000033,
    D4 = 0x00000034,
    D5 = 0x00000035,
    D6 = 0x00000036,
    D7 = 0x00000037,
    D8 = 0x00000038,
    D9 = 0x00000039,

    // Function keys F1-F12
    F1 = 0x4000003A,
    F2 = 0x4000003B,
    F3 = 0x4000003C,
    F4 = 0x4000003D,
    F5 = 0x4000003E,
    F6 = 0x4000003F,
    F7 = 0x40000040,
    F8 = 0x40000041,
    F9 = 0x40000042,
    F10 = 0x40000043,
    F11 = 0x40000044,
    F12 = 0x40000045,

    // Navigation keys
    Home = 0x4000004A,
    Left = 0x40000050,
    Right = 0x4000004F,
    Up = 0x40000052,
    Down = 0x40000051,

    // Modifier keys
    LShift = 0x400000E1,
    RShift = 0x400000E5,
    LCtrl = 0x400000E0,
    RCtrl = 0x400000E4,
    LAlt = 0x400000E2,
    RAlt = 0x400000E6,
};

enum class MouseButton : std::uint8_t {
    Left = 1,
    Middle = 2,
    Right = 3,
    X1 = 4,
    X2 = 5,
};

// Per-frame input snapshot. Driven ONLY by events (no SDL global state polling).
// Usage: BeginFrame() → ApplyEvent() for each event → query state.
class Input {
  public:
    Input();
    ~Input() = default;

    Input(const Input&) = delete;
    auto operator=(const Input&) -> Input& = delete;
    Input(Input&&) = delete;
    auto operator=(Input&&) -> Input& = delete;

    // Call at the start of each frame, before processing events.
    // Clears pressed/released/delta state from the previous frame.
    void BeginFrame();

    // Feed an event into the input snapshot.
    void ApplyEvent(const Event& event);

    // Release every held key/button after the primary window loses focus. Each previously held
    // control produces a released edge in the current frame, preventing state from remaining
    // stuck when the matching key/button-up is delivered to another native window.
    void ReleaseAllForFocusLoss() noexcept;

    // Key state queries
    [[nodiscard]] bool IsKeyDown(KeyCode key) const;
    [[nodiscard]] bool WasKeyPressed(KeyCode key) const;
    [[nodiscard]] bool WasKeyReleased(KeyCode key) const;

    // Mouse state queries
    [[nodiscard]] auto GetMousePosition() const -> std::pair<float, float>;
    [[nodiscard]] auto GetMouseDelta() const -> std::pair<float, float>;
    [[nodiscard]] bool IsMouseButtonDown(MouseButton button) const;

    // Per-frame mouse button edge queries (pressed/released this frame).
    [[nodiscard]] bool WasMouseButtonPressed(MouseButton button) const noexcept;
    [[nodiscard]] bool WasMouseButtonReleased(MouseButton button) const noexcept;

    // Per-frame mouse wheel delta (accumulated during ApplyEvent, cleared by BeginFrame).
    // dy is the typical vertical wheel; dx is horizontal (trackpad / tilt wheel).
    [[nodiscard]] auto GetMouseWheelDelta() const -> std::pair<float, float>;

    // Modifier key state queries. These reflect the latest normalized modifier flags seen in
    // KeyDown/KeyUp events. True when any left/right variant of the modifier is down.
    [[nodiscard]] bool IsCtrlDown() const noexcept;
    [[nodiscard]] bool IsShiftDown() const noexcept;
    [[nodiscard]] bool IsAltDown() const noexcept;
    [[nodiscard]] bool IsGuiDown() const noexcept;
    [[nodiscard]] auto GetModifiers() const noexcept -> KeyModifierFlags;

    // Raw backend modifier bitmask from the most recent key event. This is retained for
    // backend diagnostics/tests only; product/editor code should use GetModifiers().
    [[nodiscard]] auto GetModifierMask() const noexcept -> std::uint16_t;

  private:
    static constexpr std::int32_t kKeyRange = 512;

    std::array<bool, kKeyRange> keysDown_{};
    std::array<bool, kKeyRange> keysPressed_{};
    std::array<bool, kKeyRange> keysReleased_{};

    float mouseX_ = 0.0f;
    float mouseY_ = 0.0f;
    float mouseDeltaX_ = 0.0f;
    float mouseDeltaY_ = 0.0f;

    // Accumulated wheel delta per frame.
    float wheelDeltaX_ = 0.0f;
    float wheelDeltaY_ = 0.0f;

    // Latest normalized modifier flags and raw backend bitmask from key events.
    KeyModifierFlags modifiers_{};
    std::uint16_t modifierMask_ = 0;

    static constexpr std::uint8_t kMouseButtonCount = 6;
    std::array<bool, kMouseButtonCount> mouseButtonsDown_{};
    std::array<bool, kMouseButtonCount> mouseButtonsPressed_{};
    std::array<bool, kMouseButtonCount> mouseButtonsReleased_{};

    [[nodiscard]] static std::int32_t KeyIndex(KeyCode key) noexcept;
};

} // namespace duct::platform
