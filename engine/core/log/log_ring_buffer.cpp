#include "log_ring_buffer.h"

#include "engine/core/error/error_code.h"

#include <utility>

namespace duct::log {

RingBuffer::RingBuffer(std::size_t capacity) : capacity_(capacity) {
    entries_.reserve(capacity_);
}

Result<void> RingBuffer::Push(const Entry& entry) {
    std::scoped_lock lock(mutex_);
    if (capacity_ == 0U) {
        ++lostCount_;
        return Result<void>::Err(ErrorCode::InvalidData, "Log ring buffer capacity is zero",
                                 duct::ErrorSubsystem::Core);
    }

    if (entries_.size() < capacity_) {
        entries_.push_back(OwnedEntry::From(entry));
        return Result<void>::Ok();
    }

    entries_[start_] = OwnedEntry::From(entry);
    start_ = (start_ + 1U) % capacity_;
    ++lostCount_;
    return Result<void>::Ok();
}

std::vector<OwnedEntry> RingBuffer::Snapshot() const {
    std::scoped_lock lock(mutex_);
    std::vector<OwnedEntry> snapshot;
    snapshot.reserve(entries_.size());
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        const std::size_t index = (start_ + i) % entries_.size();
        snapshot.push_back(entries_[index]);
    }
    return snapshot;
}

std::size_t RingBuffer::Size() const {
    std::scoped_lock lock(mutex_);
    return entries_.size();
}

std::uint64_t RingBuffer::LostCount() const {
    std::scoped_lock lock(mutex_);
    return lostCount_;
}

void RingBuffer::Clear() {
    std::scoped_lock lock(mutex_);
    entries_.clear();
    start_ = 0;
    lostCount_ = 0;
}

} // namespace duct::log
