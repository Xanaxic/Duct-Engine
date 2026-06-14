#include "engine/networking/network_ids.h"

#include <cstdint>
#include <gtest/gtest.h>
#include <type_traits>
#include <unordered_map>

namespace {

using duct::networking::ChannelId;
using duct::networking::ConnectionId;
using duct::networking::kInvalidNetworkEntityId;
using duct::networking::NetworkEntityId;
using duct::networking::NetworkTick;
using duct::networking::PacketSequence;

// Compile-time distinctness (spec §4): wire-scoped ids are strong types. Sibling
// ids share no implicit conversion, and none decays to its underlying integer.
static_assert(!std::is_same_v<ConnectionId, NetworkEntityId>);
static_assert(!std::is_same_v<PacketSequence, NetworkTick>);
static_assert(!std::is_convertible_v<ConnectionId, NetworkEntityId>);
static_assert(!std::is_convertible_v<NetworkEntityId, ConnectionId>);
static_assert(!std::is_convertible_v<ConnectionId, std::uint32_t>);
static_assert(!std::is_convertible_v<std::uint32_t, ConnectionId>);
static_assert(!std::is_convertible_v<NetworkTick, std::uint64_t>);

// Underlying widths match the wire contract documented in network_ids.h.
static_assert(std::is_same_v<ConnectionId::ValueType, std::uint32_t>);
static_assert(std::is_same_v<PacketSequence::ValueType, std::uint32_t>);
static_assert(std::is_same_v<ChannelId::ValueType, std::uint8_t>);
static_assert(std::is_same_v<NetworkTick::ValueType, std::uint64_t>);
static_assert(std::is_same_v<NetworkEntityId::ValueType, std::uint32_t>);

TEST(NetworkIds, DefaultConstructsToZero) {
    EXPECT_EQ(ConnectionId{}.Value(), 0U);
    EXPECT_EQ(NetworkTick{}.Value(), 0U);
}

TEST(NetworkIds, ExplicitConstructionPreservesValue) {
    constexpr NetworkEntityId id{42};
    EXPECT_EQ(id.Value(), 42U);

    constexpr NetworkTick tick{1ULL << 40};
    EXPECT_EQ(tick.Value(), 1ULL << 40);
}

TEST(NetworkIds, EqualityComparesUnderlyingValue) {
    EXPECT_EQ(PacketSequence{7}, PacketSequence{7});
    EXPECT_NE(PacketSequence{7}, PacketSequence{8});
}

TEST(NetworkIds, InvalidNetworkEntityIdIsZero) {
    EXPECT_EQ(kInvalidNetworkEntityId.Value(), 0U);
    EXPECT_NE(kInvalidNetworkEntityId, NetworkEntityId{1});
}

TEST(NetworkIds, UsableAsHashedMapKey) {
    std::unordered_map<NetworkEntityId, int, NetworkEntityId::Hash> map;
    map[NetworkEntityId{3}] = 30;
    map[NetworkEntityId{4}] = 40;

    ASSERT_TRUE(map.contains(NetworkEntityId{3}));
    EXPECT_EQ(map.at(NetworkEntityId{3}), 30);
    EXPECT_EQ(map.at(NetworkEntityId{4}), 40);
    EXPECT_FALSE(map.contains(NetworkEntityId{5}));
}

} // namespace
