#include "engine/networking/packet_writer.h"
#include "engine/replication/replication_wire.h"
#include "engine/replication/snapshot.h"

#include <array>
#include <cstddef>
#include <gtest/gtest.h>
#include <limits>
#include <vector>

using duct::networking::NetworkEntityId;
using duct::networking::NetworkTick;
using duct::networking::PacketWriter;
using duct::replication::SnapshotComponentPayload;
using duct::replication::SnapshotEntityPayload;
using duct::replication::SnapshotPayload;

TEST(ReplicationSnapshot, EncodeDecodeRoundTrip) {
    SnapshotPayload snapshot;
    snapshot.tick = NetworkTick{77};
    snapshot.entities.push_back(SnapshotEntityPayload{
        .networkId = NetworkEntityId{3},
        .components = {SnapshotComponentPayload{
            .typeHash = 0x10,
            .schemaHash = 0x20,
            .payload = {std::byte{0xAA}, std::byte{0xBB}},
        }},
    });

    auto bytes = duct::replication::EncodeSnapshot(snapshot);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();
    auto decoded = duct::replication::DecodeSnapshot(bytes.Unwrap());
    ASSERT_TRUE(decoded.IsOk()) << decoded.GetError().Message();
    EXPECT_EQ(decoded.Unwrap().tick, NetworkTick{77});
    ASSERT_EQ(decoded.Unwrap().entities.size(), 1U);
    EXPECT_EQ(decoded.Unwrap().entities[0].networkId, NetworkEntityId{3});
    ASSERT_EQ(decoded.Unwrap().entities[0].components.size(), 1U);
    EXPECT_EQ(decoded.Unwrap().entities[0].components[0].payload.size(), 2U);
}

TEST(ReplicationSnapshot, GoldenBytesPinFixedWireLayout) {
    SnapshotPayload snapshot;
    snapshot.tick = NetworkTick{0x0102030405060708ULL};
    snapshot.entities.push_back(SnapshotEntityPayload{
        .networkId = NetworkEntityId{0x0A0B0C0DU},
        .components = {SnapshotComponentPayload{
            .typeHash = 0x1112131415161718ULL,
            .schemaHash = 0x2122232425262728ULL,
            .payload = {std::byte{0xAA}, std::byte{0xBB}, std::byte{0xCC}},
        }},
    });

    auto bytes = duct::replication::EncodeSnapshot(snapshot);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();

    const std::array<std::byte, 46> expected{
        std::byte{0x02}, std::byte{0x01}, std::byte{0x00}, // header: Snapshot, version 1
        std::byte{0x08}, std::byte{0x07}, std::byte{0x06}, std::byte{0x05}, // tick, little-endian
        std::byte{0x04}, std::byte{0x03}, std::byte{0x02}, std::byte{0x01},
        std::byte{0x01}, std::byte{0x00}, std::byte{0x00}, std::byte{0x00}, // entity count = 1
        std::byte{0x0D}, std::byte{0x0C}, std::byte{0x0B}, std::byte{0x0A}, // NetworkEntityId
        std::byte{0x01}, std::byte{0x00}, std::byte{0x00}, std::byte{0x00}, // component count = 1
        std::byte{0x18}, std::byte{0x17}, std::byte{0x16}, std::byte{0x15}, // type hash
        std::byte{0x14}, std::byte{0x13}, std::byte{0x12}, std::byte{0x11},
        std::byte{0x28}, std::byte{0x27}, std::byte{0x26}, std::byte{0x25}, // schema hash
        std::byte{0x24}, std::byte{0x23}, std::byte{0x22}, std::byte{0x21},
        std::byte{0x03}, std::byte{0x00}, std::byte{0x00}, std::byte{0x00}, // payload size = 3
        std::byte{0xAA}, std::byte{0xBB}, std::byte{0xCC},                  // payload
    };

    const auto data = bytes.Unwrap();
    ASSERT_EQ(data.size(), expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        EXPECT_EQ(data[i], expected[i]) << "byte index " << i;
    }

    auto decoded = duct::replication::DecodeSnapshot(expected);
    ASSERT_TRUE(decoded.IsOk()) << decoded.GetError().Message();
    EXPECT_EQ(decoded.Unwrap().tick, snapshot.tick);
    ASSERT_EQ(decoded.Unwrap().entities.size(), 1U);
    EXPECT_EQ(decoded.Unwrap().entities[0].networkId, snapshot.entities[0].networkId);
    ASSERT_EQ(decoded.Unwrap().entities[0].components.size(), 1U);
    EXPECT_EQ(decoded.Unwrap().entities[0].components[0].typeHash,
              snapshot.entities[0].components[0].typeHash);
    EXPECT_EQ(decoded.Unwrap().entities[0].components[0].schemaHash,
              snapshot.entities[0].components[0].schemaHash);
    EXPECT_EQ(decoded.Unwrap().entities[0].components[0].payload,
              snapshot.entities[0].components[0].payload);
}

TEST(ReplicationSnapshot, EmptySnapshotIsValid) {
    SnapshotPayload snapshot{.tick = NetworkTick{0}, .entities = {}};
    auto bytes = duct::replication::EncodeSnapshot(snapshot);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();
    auto decoded = duct::replication::DecodeSnapshot(bytes.Unwrap());
    ASSERT_TRUE(decoded.IsOk()) << decoded.GetError().Message();
    EXPECT_TRUE(decoded.Unwrap().entities.empty());
}

TEST(ReplicationSnapshot, TruncatedOrTrailingBytesFail) {
    SnapshotPayload snapshot{.tick = NetworkTick{1}, .entities = {}};
    auto bytes = duct::replication::EncodeSnapshot(snapshot);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();
    auto data = bytes.Unwrap();

    auto truncated = data;
    truncated.pop_back();
    EXPECT_TRUE(duct::replication::DecodeSnapshot(truncated).IsErr());

    data.push_back(std::byte{0});
    EXPECT_TRUE(duct::replication::DecodeSnapshot(data).IsErr());
}

TEST(ReplicationSnapshot, OversizedPacketRejectedBeforeDecode) {
    const std::vector<std::byte> oversized(duct::networking::kMaxPacketBytes + 1, std::byte{0});
    auto result = duct::replication::DecodeSnapshot(oversized);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ReplicationSnapshot, ExcessiveEntityCountFailsBeforeReserve) {
    PacketWriter writer;
    ASSERT_TRUE(
        duct::replication::WriteHeader(writer, duct::replication::PacketKind::Snapshot).IsOk());
    ASSERT_TRUE(writer.WriteU64(1).IsOk());
    ASSERT_TRUE(writer.WriteU32(std::numeric_limits<std::uint32_t>::max()).IsOk());

    auto result = duct::replication::DecodeSnapshot(writer.Bytes());
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ReplicationSnapshot, ExcessiveComponentCountFailsBeforeReserve) {
    PacketWriter writer;
    ASSERT_TRUE(
        duct::replication::WriteHeader(writer, duct::replication::PacketKind::Snapshot).IsOk());
    ASSERT_TRUE(writer.WriteU64(1).IsOk());
    ASSERT_TRUE(writer.WriteU32(1).IsOk());
    ASSERT_TRUE(duct::replication::WriteNetworkEntityId(writer, NetworkEntityId{7}).IsOk());
    ASSERT_TRUE(writer.WriteU32(std::numeric_limits<std::uint32_t>::max()).IsOk());

    auto result = duct::replication::DecodeSnapshot(writer.Bytes());
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}
