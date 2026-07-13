#include "engine/networking/loopback_transport.h"

namespace duct::networking {

auto LoopbackTransport::Send(ConnectionId to, ChannelId channel, std::span<const std::byte> payload)
    -> Result<void> {
    if (queue_.size() >= kLoopbackQueueCapacity) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "LoopbackTransport: send queue is full (backpressure)",
                                 duct::ErrorSubsystem::Networking);
    }
    // Copy the payload on enqueue: the caller's span may be invalidated as soon
    // as this call returns. Single-endpoint echo — `from` mirrors the `to` the
    // caller addressed, so a subsequent Poll observes the packet.
    queue_.push_back(ReceivedPacket{
        .from = to,
        .channel = channel,
        .bytes = std::vector<std::byte>(payload.begin(), payload.end()),
    });
    return Result<void>::Ok();
}

auto LoopbackTransport::Poll() -> Result<std::optional<ReceivedPacket>> {
    // Empty queue is a normal state, not an error.
    if (queue_.empty()) {
        return Result<std::optional<ReceivedPacket>>::Ok(std::nullopt);
    }
    auto packet = std::move(queue_.front());
    queue_.pop_front();
    return Result<std::optional<ReceivedPacket>>::Ok(std::move(packet));
}

auto LoopbackTransport::QueuedCount() const noexcept -> std::size_t {
    return queue_.size();
}

auto LoopbackTransport::IsEmpty() const noexcept -> bool {
    return queue_.empty();
}

} // namespace duct::networking
