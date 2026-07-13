#include "engine/replication/snapshot.h"
#include "engine/networking/packet_writer.h"
#include "engine/replication/replication_wire.h"

#include <gtest/gtest.h>

#include <limits>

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

TEST(ReplicationSnapshot, ExcessiveEntityCountFailsBeforeReserve) {
    PacketWriter writer;
    ASSERT_TRUE(duct::replication::WriteHeader(writer, duct::replication::PacketKind::Snapshot)
                    .IsOk());
    ASSERT_TRUE(writer.WriteU64(1).IsOk());
    ASSERT_TRUE(writer.WriteU32(std::numeric_limits<std::uint32_t>::max()).IsOk());

    auto result = duct::replication::DecodeSnapshot(writer.Bytes());
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ReplicationSnapshot, ExcessiveComponentCountFailsBeforeReserve) {
    PacketWriter writer;
    ASSERT_TRUE(duct::replication::WriteHeader(writer, duct::replication::PacketKind::Snapshot)
                    .IsOk());
    ASSERT_TRUE(writer.WriteU64(1).IsOk());
    ASSERT_TRUE(writer.WriteU32(1).IsOk());
    ASSERT_TRUE(duct::replication::WriteNetworkEntityId(writer, NetworkEntityId{7}).IsOk());
    ASSERT_TRUE(writer.WriteU32(std::numeric_limits<std::uint32_t>::max()).IsOk());

    auto result = duct::replication::DecodeSnapshot(writer.Bytes());
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}
