#pragma once

#include "engine/core/error/result.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace duct {
namespace platform {

enum class EventType : std::uint8_t {
    Quit,
    WindowClose,
    WindowResize,
    WindowFramebufferResize,
    WindowFocus,
    KeyDown,
    KeyUp,
    MouseMove,
    MouseButtonDown,
    MouseButtonUp,
    MouseWheel,
};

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
    std::uint16_t mods = 0;
    bool repeat = false;
};

struct MouseMoveData {
    float x = 0.0f;
    float y = 0.0f;
    float dx = 0.0f;
    float dy = 0.0f;
};

struct MouseButtonData {
    std::uint8_t button = 0;
};

struct MouseWheelData {
    float dx = 0.0f;
    float dy = 0.0f;
};

struct Event {
    EventType type = EventType::Quit;
    std::uint32_t windowId = 0;

    union Data {
        WindowResizeData windowResize;
        WindowFramebufferResizeData windowFramebufferResize;
        WindowFocusData windowFocus;
        KeyData key;
        MouseMoveData mouseMove;
        MouseButtonData mouseButton;
        MouseWheelData mouseWheel;

        Data() : windowResize{} {}
    } data;
};

// ── Event Queue ────────────────────────────────────────────────────
// Fixed-capacity ring buffer. Main-thread only (Phase 0).
// When full, Push rejects the new event and returns an explicit error.

class EventQueue {
public:
    static constexpr std::size_t kDefaultCapacity = 256;

    explicit EventQueue(std::size_t capacity = kDefaultCapacity);
    ~EventQueue();

    EventQueue(const EventQueue&) = delete;
    auto operator=(const EventQueue&) -> EventQueue& = delete;
    EventQueue(EventQueue&& other) noexcept;
    auto operator=(EventQueue&& other) noexcept -> EventQueue&;

    [[nodiscard]] auto Push(const Event& event) -> Result<void>;
    [[nodiscard]] auto Push(Event&& event) -> Result<void>;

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

} // namespace platform
} // namespace duct
