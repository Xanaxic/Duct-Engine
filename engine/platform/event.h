#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/display.h"
#include "engine/platform/window_id.h"
#include "engine/platform/window_types.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace duct::platform {

enum class EventType : std::uint8_t {
    Quit,
    WindowClose,
    WindowResize,
    WindowFramebufferResize,
    WindowInteractiveResizeBegin,
    WindowInteractiveResizeEnd,
    WindowFocus,
    KeyDown,
    KeyUp,
    MouseMove,
    MouseButtonDown,
    MouseButtonUp,
    MouseWheel,
    // Text input: one or more UTF-8 code points typed by the user.
    // SDL text input must be enabled first via Window::SetTextInputEnabled(true).
    TextInput,
    // Window display/content scale changed (e.g. window moved to a different DPI monitor).
    WindowDisplayScaleChanged,
    // Targeted lifecycle facts required by multi-window owners.
    WindowMoved,
    WindowPointerEnter,
    WindowPointerLeave,
    WindowMinimized,
    WindowRestored,
};

enum class KeyModifier : std::uint8_t {
    Ctrl,
    Shift,
    Alt,
    Gui,
};

[[nodiscard]] constexpr auto KeyModifierBit(KeyModifier modifier) noexcept -> std::uint8_t {
    switch (modifier) {
    case KeyModifier::Ctrl:
        return 1u << 0u;
    case KeyModifier::Shift:
        return 1u << 1u;
    case KeyModifier::Alt:
        return 1u << 2u;
    case KeyModifier::Gui:
        return 1u << 3u;
    }
    return 0;
}

struct KeyModifierFlags {
    std::uint8_t bits = 0;

    [[nodiscard]] constexpr bool Has(KeyModifier modifier) const noexcept {
        return (bits & KeyModifierBit(modifier)) != 0;
    }
};

[[nodiscard]] constexpr auto operator|(KeyModifierFlags flags, KeyModifier modifier) noexcept
    -> KeyModifierFlags {
    flags.bits = static_cast<std::uint8_t>(flags.bits | KeyModifierBit(modifier));
    return flags;
}

[[nodiscard]] constexpr auto operator|(KeyModifier lhs, KeyModifier rhs) noexcept
    -> KeyModifierFlags {
    return KeyModifierFlags{
        .bits = static_cast<std::uint8_t>(KeyModifierBit(lhs) | KeyModifierBit(rhs))};
}

struct WindowResizeData {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

struct WindowFramebufferResizeData {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

struct WindowFocusData {
    bool gained = false;
};

struct KeyData {
    std::int32_t key = 0;
    KeyModifierFlags modifiers{};
    // Transitional backend diagnostic mask. Product/editor code must use modifiers.
    std::uint16_t mods = 0;
    bool repeat = false;
};

/// Pointer position relative to the target window's client area, in logical coordinates.
/// Fractional and negative values are valid (capture can move the pointer outside the window).
struct WindowLocalLogicalPosition {
    float x = 0.0F;
    float y = 0.0F;

    auto operator==(const WindowLocalLogicalPosition&) const noexcept -> bool = default;
};

/// Position carried by a mouse event. Each coordinate domain has an explicit validity bit; zero
/// is a valid coordinate and must never be used as a missing-value sentinel.
struct PointerEventPositionData {
    WindowLocalLogicalPosition local{};
    DesktopLogicalPosition desktop{};
    bool hasLocal = false;
    bool hasDesktop = false;
};

struct MouseMoveData {
    PointerEventPositionData position{};
    float dx = 0.0f;
    float dy = 0.0f;
};

struct MouseButtonData {
    PointerEventPositionData position{};
    std::uint8_t button = 0;
};

struct MouseWheelData {
    PointerEventPositionData position{};
    float dx = 0.0f;
    float dy = 0.0f;
};

// UTF-8 text input from SDL_EVENT_TEXT_INPUT.
// The text is stored as a bounded fixed buffer.  When SDL delivers text that
// exceeds kMaxUtf8Bytes bytes the converter splits it across multiple TextInput
// events on code-point boundaries — never splitting a multi-byte sequence.
struct TextInputData {
    static constexpr std::uint8_t kMaxUtf8Bytes = 32;
    // One extra byte reserved for a trailing NUL so the buffer is always a valid
    // C string even when all kMaxUtf8Bytes payload bytes are used.  The converter
    // guarantees utf8[length] == '\0', which lets consumers (e.g. ImGui's
    // AddInputCharactersUTF8) treat utf8 as NUL-terminated without copying.
    char utf8[kMaxUtf8Bytes + 1] = {};
    std::uint8_t length = 0; // valid bytes in utf8[], always <= kMaxUtf8Bytes
};

// Emitted when SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED fires for a window, or
// when the initial display scale is queried at startup.
struct WindowDisplayScaleData {
    float scale = 1.0f;
};

struct Event {
    EventType type = EventType::Quit;
    WindowId windowId{};

    union Data {
        WindowResizeData windowResize;
        WindowFramebufferResizeData windowFramebufferResize;
        WindowLogicalPosition windowMoved;
        WindowFocusData windowFocus;
        KeyData key;
        MouseMoveData mouseMove;
        MouseButtonData mouseButton;
        MouseWheelData mouseWheel;
        TextInputData textInput;
        WindowDisplayScaleData windowDisplayScale;

        // TextInputData is the largest payload and value-initializes the full storage used by all
        // current payloads. This keeps fields added with zero/false compatibility defaults
        // deterministic when legacy producers activate a union member by assigning one field.
        Data() : textInput{} {}
    } data;
};

// ── Event Queue ────────────────────────────────────────────────────
// Fixed-capacity ring buffer. Main-thread only.
// PushCoalescing applies the PollEvents burst policy without growing the queue.
// When full, pushes reject the new event and return an explicit budget diagnostic.

class EventQueue {
  public:
    static constexpr std::size_t kDefaultCapacity = 256;
    // One retained fact per coalescible type per WindowId in a poll epoch. Keep in sync with
    // PushCoalescing: WindowMoved, WindowResize, WindowFramebufferResize,
    // WindowDisplayScaleChanged, and MouseMove.
    static constexpr std::size_t kCoalescibleTypeCount = 5;

    explicit EventQueue(std::size_t capacity = kDefaultCapacity);
    ~EventQueue();

    EventQueue(const EventQueue&) = delete;
    auto operator=(const EventQueue&) -> EventQueue& = delete;
    EventQueue(EventQueue&& other) noexcept;
    auto operator=(EventQueue&& other) noexcept -> EventQueue&;

    [[nodiscard]] auto Push(const Event& event) -> Result<void>;
    [[nodiscard]] auto Push(Event&& event) -> Result<void>;

    // Coalesces only redundant move/resize/display-scale/mouse-motion events for the same valid
    // WindowId within the current queue segment. Every other event is an ordering barrier.
    [[nodiscard]] auto PushCoalescing(const Event& event) -> Result<void>;

    // Drain all events and clear the queue. Returns events in FIFO order.
    [[nodiscard]] std::vector<Event> Drain();

    [[nodiscard]] bool IsEmpty() const noexcept;
    [[nodiscard]] std::size_t GetCount() const noexcept;
    [[nodiscard]] std::size_t GetCapacity() const noexcept;

    void Clear();

  private:
    std::vector<Event> buffer_;
    std::size_t capacity_ = 0;
    std::size_t head_ = 0; // read index
    std::size_t tail_ = 0; // write index
    std::size_t count_ = 0;
};

} // namespace duct::platform
