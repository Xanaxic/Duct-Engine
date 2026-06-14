#pragma once

#include "engine/core/error/result.h"
#include "engine/networking/network_ids.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <vector>

namespace duct::networking {

// Maximum number of packets buffered in the loopback queue before Send applies
// backpressure. A fixed, visible bound — never unbounded growth. See spec §6.2.
inline constexpr std::size_t kLoopbackQueueCapacity = 1024;

// A packet received from the transport. Owns its bytes (copied on enqueue), so
// its lifetime is independent of whatever buffer the sender passed.
struct ReceivedPacket {
    ConnectionId from;  // local routing metadata — NOT from the wire payload
    ChannelId channel;
    std::vector<std::byte> bytes;
};

// LoopbackTransport is an in-memory, single-endpoint echo transport.
//
// It exists so the codec + transport INTERFACE and its tests can stand up
// without any real socket (UDP / ENet / Steam are all out of scope for this
// batch). A future real transport implements the same Send/Poll shape and
// replaces loopback.
//
// Semantics (spec §6.2):
//   - Send copies the payload into the queue; the caller's span may be
//     invalidated immediately after the call returns.
//   - Single-endpoint echo: Send(to=X, ...) enqueues a packet whose `from == X`,
//     so a subsequent Poll observes it. This batch does NOT model multi-endpoint
//     routing or a LoopbackPair — that is the shape of a future real transport.
//   - ConnectionId is local routing metadata; it is never placed into a packet
//     payload and never travels on the wire.
//   - An empty queue is a NORMAL state: Poll returns Ok(std::nullopt), data
//     returns Ok(ReceivedPacket). Err is reserved for genuine failures. "No data"
//     is never signalled with Err.
//   - Backpressure: at kLoopbackQueueCapacity, Send returns Err — never silent
//     drop, never unbounded growth.
class LoopbackTransport {
  public:
    auto Send(ConnectionId to, ChannelId channel, std::span<const std::byte> payload)
        -> Result<void>;

    auto Poll() -> Result<std::optional<ReceivedPacket>>;

    [[nodiscard]] auto QueuedCount() const noexcept -> std::size_t;
    [[nodiscard]] auto IsEmpty() const noexcept -> bool;

  private:
    std::deque<ReceivedPacket> queue_;
};

} // namespace duct::networking
