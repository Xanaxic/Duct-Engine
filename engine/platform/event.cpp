#include "event.h"

#include <algorithm>
#include <utility>

namespace duct::platform {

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
        return Result<void>::Err(ErrorCode::PoolExhausted, "EventQueue is full",
                                 duct::ErrorSubsystem::Platform);
    }
    buffer_[tail_] = event;
    tail_ = (tail_ + 1) % capacity_;
    ++count_;
    return Result<void>::Ok();
}

auto EventQueue::Push(Event&& event) -> Result<void> {
    if (capacity_ == 0 || count_ >= capacity_) {
        return Result<void>::Err(ErrorCode::PoolExhausted, "EventQueue is full",
                                 duct::ErrorSubsystem::Platform);
    }
    buffer_[tail_] = std::move(event);
    tail_ = (tail_ + 1) % capacity_;
    ++count_;
    return Result<void>::Ok();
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
