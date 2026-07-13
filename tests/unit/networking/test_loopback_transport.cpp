#include "engine/networking/loopback_transport.h"

#include <cstddef>
#include <gtest/gtest.h>
#include <vector>

namespace {

using duct::networking::ChannelId;
using duct::networking::ConnectionId;
using duct::networking::kLoopbackQueueCapacity;
using duct::networking::LoopbackTransport;

[[nodiscard]] auto MakeBytes(std::initializer_list<int> values) -> std::vector<std::byte> {
    std::vector<std::byte> bytes;
    bytes.reserve(values.size());
    for (int v : values) {
        bytes.push_back(static_cast<std::byte>(v));
    }
    return bytes;
}

TEST(LoopbackTransport, EmptyQueuePollReturnsOkNullopt) {
    // Empty queue is a NORMAL state, not an error (spec §6.2).
    LoopbackTransport transport;
    EXPECT_TRUE(transport.IsEmpty());

    auto polled = transport.Poll();
    ASSERT_TRUE(polled.IsOk());
    EXPECT_FALSE(polled.Unwrap().has_value());
}

TEST(LoopbackTransport, SendThenPollRoundTripsBytes) {
    LoopbackTransport transport;
    const auto payload = MakeBytes({0x10, 0x20, 0x30});
    ASSERT_TRUE(transport.Send(ConnectionId{1}, ChannelId{2}, payload).IsOk());

    auto polled = transport.Poll();
    ASSERT_TRUE(polled.IsOk());
    ASSERT_TRUE(polled.Unwrap().has_value());

    const auto& packet = polled.Unwrap().value();
    EXPECT_EQ(packet.channel, ChannelId{2});
    ASSERT_EQ(packet.bytes.size(), 3U);
    EXPECT_EQ(packet.bytes[0], std::byte{0x10});
    EXPECT_EQ(packet.bytes[2], std::byte{0x30});
}

TEST(LoopbackTransport, SingleEndpointEchoFromEqualsTo) {
    // Single-endpoint echo: Send(to=X) yields a packet whose from == X.
    LoopbackTransport transport;
    const auto payload = MakeBytes({0xAB});
    ASSERT_TRUE(transport.Send(ConnectionId{7}, ChannelId{0}, payload).IsOk());

    auto polled = transport.Poll();
    ASSERT_TRUE(polled.IsOk());
    ASSERT_TRUE(polled.Unwrap().has_value());
    EXPECT_EQ(polled.Unwrap().value().from, ConnectionId{7});
}

TEST(LoopbackTransport, SendCopiesPayloadIndependentOfCaller) {
    // The caller's buffer may change after Send; the queued packet must not.
    LoopbackTransport transport;
    std::vector<std::byte> payload = MakeBytes({0x01, 0x02});
    ASSERT_TRUE(transport.Send(ConnectionId{1}, ChannelId{0}, payload).IsOk());

    payload[0] = std::byte{0xFF}; // mutate after send
    payload.clear();

    auto polled = transport.Poll();
    ASSERT_TRUE(polled.IsOk());
    ASSERT_TRUE(polled.Unwrap().has_value());
    ASSERT_EQ(polled.Unwrap().value().bytes.size(), 2U);
    EXPECT_EQ(polled.Unwrap().value().bytes[0], std::byte{0x01}); // unchanged
}

TEST(LoopbackTransport, PreservesFifoOrder) {
    LoopbackTransport transport;
    ASSERT_TRUE(transport.Send(ConnectionId{1}, ChannelId{0}, MakeBytes({0xA1})).IsOk());
    ASSERT_TRUE(transport.Send(ConnectionId{1}, ChannelId{0}, MakeBytes({0xA2})).IsOk());

    EXPECT_EQ(transport.Poll().Unwrap().value().bytes[0], std::byte{0xA1});
    EXPECT_EQ(transport.Poll().Unwrap().value().bytes[0], std::byte{0xA2});
    EXPECT_FALSE(transport.Poll().Unwrap().has_value());
}

TEST(LoopbackTransport, FullQueueSendReturnsErrNoSilentDrop) {
    LoopbackTransport transport;
    const auto payload = MakeBytes({0x00});
    for (std::size_t i = 0; i < kLoopbackQueueCapacity; ++i) {
        ASSERT_TRUE(transport.Send(ConnectionId{1}, ChannelId{0}, payload).IsOk());
    }
    EXPECT_EQ(transport.QueuedCount(), kLoopbackQueueCapacity);

    auto overflow = transport.Send(ConnectionId{1}, ChannelId{0}, payload);
    ASSERT_TRUE(overflow.IsErr());
    EXPECT_EQ(overflow.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(transport.QueuedCount(), kLoopbackQueueCapacity); // nothing dropped or added
}

} // namespace
