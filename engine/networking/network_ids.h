#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>

namespace duct::networking {

// Wire-scoped runtime identity (see docs/plans/batch-N0-network-foundation-contract-spec.md §4).
//
// These ids identify connections, packets, channels, ticks, and replicated
// entities for the duration of a single networking connection / session /
// protocol run. They are strong types (not bare std::uint32_t aliases) so the
// compiler rejects using one where another is expected.
//
// IMPORTANT — this differs from duct::ecs scheduler ids, which are never
// serialized at all. SOME of these ARE written to the wire (sequence, channel,
// tick, entity id), because a sequence number the peer cannot read is
// meaningless. But NONE of them is PERSISTENT:
//   - none may be written to disk, saved, or embedded in an asset/scene/save;
//   - none may be used as a cross-session stable identity;
//   - NetworkEntityId is reconciled to a persistent core::SceneEntityId through a
//     server-held runtime map and NEVER replaces SceneEntityId / AssetId.

namespace detail {

/// Tag-based strong integer id. Distinct Tag types produce distinct, mutually
/// non-convertible C++ types even when the underlying integer matches. Only the
/// explicit constructor and Value() accessor cross the type boundary, so an id
/// can never implicitly decay to its underlying integer or to a sibling id.
template <typename Tag, typename Underlying> struct StrongId {
    using ValueType = Underlying;

    Underlying value = 0;

    constexpr StrongId() noexcept = default;
    constexpr explicit StrongId(Underlying v) noexcept : value(v) {}

    [[nodiscard]] constexpr auto Value() const noexcept -> Underlying { return value; }

    friend constexpr auto operator==(StrongId a, StrongId b) noexcept -> bool {
        return a.value == b.value;
    }
    friend constexpr auto operator!=(StrongId a, StrongId b) noexcept -> bool {
        return a.value != b.value;
    }

    struct Hash {
        auto operator()(StrongId id) const noexcept -> std::size_t {
            return std::hash<Underlying>{}(id.value);
        }
    };
};

struct ConnectionIdTag;
struct PacketSequenceTag;
struct ChannelIdTag;
struct NetworkTickTag;
struct NetworkEntityIdTag;

} // namespace detail

/// Local routing handle for a connected peer. Process-local ONLY — never written
/// to a packet payload, never on the wire. Maps to a transport-level peer.
using ConnectionId = detail::StrongId<detail::ConnectionIdTag, std::uint32_t>;

/// Monotonic per-connection packet sequence number. On the wire; valid only
/// within its connection.
using PacketSequence = detail::StrongId<detail::PacketSequenceTag, std::uint32_t>;

/// Transport channel index. On the wire; valid only within the negotiated
/// protocol. Matches the 0-255 channel space described in 26-networking.md.
using ChannelId = detail::StrongId<detail::ChannelIdTag, std::uint8_t>;

/// Authoritative simulation tick counter. On the wire; valid only within a
/// session. 64-bit so it never wraps at realistic tick rates.
using NetworkTick = detail::StrongId<detail::NetworkTickTag, std::uint64_t>;

/// Server-assigned, session-scoped network entity id. On the wire (e.g. future
/// spawn packets); reconciled to a persistent core::SceneEntityId via a
/// server-held runtime map. NEVER persisted, NEVER replaces SceneEntityId.
using NetworkEntityId = detail::StrongId<detail::NetworkEntityIdTag, std::uint32_t>;

/// Reserved invalid network entity id (0). The server allocates from 1 upward
/// (see 26-networking.md); 0 is permanently invalid.
inline constexpr NetworkEntityId kInvalidNetworkEntityId{};

} // namespace duct::networking
