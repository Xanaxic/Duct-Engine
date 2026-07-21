#include "event.h"

#include <cmath>
#include <string>
#include <string_view>
#include <utility>

namespace duct::platform {

namespace {

[[nodiscard]] auto EventTypeName(EventType type) noexcept -> std::string_view {
    switch (type) {
    case EventType::Quit:
        return "Quit";
    case EventType::WindowClose:
        return "WindowClose";
    case EventType::WindowResize:
        return "WindowResize";
    case EventType::WindowFramebufferResize:
        return "WindowFramebufferResize";
    case EventType::WindowInteractiveResizeBegin:
        return "WindowInteractiveResizeBegin";
    case EventType::WindowInteractiveResizeEnd:
        return "WindowInteractiveResizeEnd";
    case EventType::WindowFocus:
        return "WindowFocus";
    case EventType::KeyDown:
        return "KeyDown";
    case EventType::KeyUp:
        return "KeyUp";
    case EventType::MouseMove:
        return "MouseMove";
    case EventType::MouseButtonDown:
        return "MouseButtonDown";
    case EventType::MouseButtonUp:
        return "MouseButtonUp";
    case EventType::MouseWheel:
        return "MouseWheel";
    case EventType::TextInput:
        return "TextInput";
    case EventType::WindowDisplayScaleChanged:
        return "WindowDisplayScaleChanged";
    case EventType::WindowMoved:
        return "WindowMoved";
    case EventType::WindowPointerEnter:
        return "WindowPointerEnter";
    case EventType::WindowPointerLeave:
        return "WindowPointerLeave";
    case EventType::WindowMinimized:
        return "WindowMinimized";
    case EventType::WindowRestored:
        return "WindowRestored";
    }
    return "Unknown";
}

[[nodiscard]] auto BuildBudgetExceededMessage(const Event& event, std::size_t count,
                                              std::size_t capacity) -> std::string {
    std::string message{"EventQueue budget exceeded: type="};
    message += EventTypeName(event.type);
    message += " window={index=";
    message += std::to_string(event.windowId.index);
    message += ",generation=";
    message += std::to_string(event.windowId.generation);
    message += "} count=";
    message += std::to_string(count);
    message += " capacity=";
    message += std::to_string(capacity);
    return message;
}

[[nodiscard]] auto IsCoalescible(const Event& event) noexcept -> bool {
    if (!event.windowId.IsValid()) {
        return false;
    }
    switch (event.type) {
    case EventType::WindowMoved:
    case EventType::WindowResize:
    case EventType::WindowFramebufferResize:
    case EventType::WindowDisplayScaleChanged:
    case EventType::MouseMove:
        return true;
    default:
        return false;
    }
}

[[nodiscard]] auto MergeCoalescibleEvent(const Event& retained, Event& latest) noexcept -> bool {
    if (latest.type != EventType::MouseMove) {
        return true;
    }

    const float retainedDx = retained.data.mouseMove.dx;
    const float retainedDy = retained.data.mouseMove.dy;
    const float latestDx = latest.data.mouseMove.dx;
    const float latestDy = latest.data.mouseMove.dy;
    if (!std::isfinite(retainedDx) || !std::isfinite(retainedDy) || !std::isfinite(latestDx) ||
        !std::isfinite(latestDy)) {
        return false;
    }

    const float mergedDx = retainedDx + latestDx;
    const float mergedDy = retainedDy + latestDy;
    if (!std::isfinite(mergedDx) || !std::isfinite(mergedDy)) {
        return false;
    }
    latest.data.mouseMove.dx = mergedDx;
    latest.data.mouseMove.dy = mergedDy;
    return true;
}

} // namespace

// ── EventQueue ─────────────────────────────────────────────────────

EventQueue::EventQueue(std::size_t capacity)
    : buffer_(capacity), capacity_(capacity), head_(0), tail_(0), count_(0) {}

EventQueue::~EventQueue() = default;

EventQueue::EventQueue(EventQueue&& other) noexcept
    : buffer_(std::move(other.buffer_)), capacity_(other.capacity_), head_(other.head_),
      tail_(other.tail_), count_(other.count_) {
    other.capacity_ = 0;
    other.head_ = 0;
    other.tail_ = 0;
    other.count_ = 0;
}

auto EventQueue::operator=(EventQueue&& other) noexcept -> EventQueue& {
    if (this != &other) {
        buffer_ = std::move(other.buffer_);
        capacity_ = other.capacity_;
        head_ = other.head_;
        tail_ = other.tail_;
        count_ = other.count_;
        other.capacity_ = 0;
        other.head_ = 0;
        other.tail_ = 0;
        other.count_ = 0;
    }
    return *this;
}

auto EventQueue::Push(const Event& event) -> Result<void> {
    if (capacity_ == 0 || count_ >= capacity_) {
        return Result<void>::Err(ErrorCode::PoolExhausted,
                                 BuildBudgetExceededMessage(event, count_, capacity_),
                                 duct::ErrorSubsystem::Platform);
    }
    buffer_[tail_] = event;
    tail_ = (tail_ + 1) % capacity_;
    ++count_;
    return Result<void>::Ok();
}

auto EventQueue::Push(Event&& event) -> Result<void> {
    if (capacity_ == 0 || count_ >= capacity_) {
        return Result<void>::Err(ErrorCode::PoolExhausted,
                                 BuildBudgetExceededMessage(event, count_, capacity_),
                                 duct::ErrorSubsystem::Platform);
    }
    buffer_[tail_] = std::move(event);
    tail_ = (tail_ + 1) % capacity_;
    ++count_;
    return Result<void>::Ok();
}

auto EventQueue::PushCoalescing(const Event& event) -> Result<void> {
    if (IsCoalescible(event)) {
        for (std::size_t logicalEnd = count_; logicalEnd > 0; --logicalEnd) {
            const std::size_t logicalIndex = logicalEnd - 1U;
            const std::size_t physicalIndex = (head_ + logicalIndex) % capacity_;
            const Event& retained = buffer_[physicalIndex];
            if (!IsCoalescible(retained)) {
                break;
            }
            if (retained.type != event.type || retained.windowId != event.windowId) {
                continue;
            }

            Event merged = event;
            if (!MergeCoalescibleEvent(retained, merged)) {
                break;
            }

            // Move the retained fact to its last-occurrence position. This preserves ordering
            // across interleaved windows and event types without an auxiliary map or vector.
            for (std::size_t shift = logicalIndex; shift + 1U < count_; ++shift) {
                const std::size_t destination = (head_ + shift) % capacity_;
                const std::size_t source = (head_ + shift + 1U) % capacity_;
                buffer_[destination] = std::move(buffer_[source]);
            }
            const std::size_t last = (head_ + count_ - 1U) % capacity_;
            buffer_[last] = std::move(merged);
            return Result<void>::Ok();
        }
    }
    return Push(event);
}

std::vector<Event> EventQueue::Drain() {
    std::vector<Event> result;
    result.reserve(count_);
    while (count_ > 0) {
        result.push_back(std::move(buffer_[head_]));
        head_ = (head_ + 1) % capacity_;
        --count_;
    }
    return result;
}

bool EventQueue::IsEmpty() const noexcept {
    return count_ == 0;
}

std::size_t EventQueue::GetCount() const noexcept {
    return count_;
}

std::size_t EventQueue::GetCapacity() const noexcept {
    return capacity_;
}

void EventQueue::Clear() {
    head_ = 0;
    tail_ = 0;
    count_ = 0;
}

} // namespace duct::platform
