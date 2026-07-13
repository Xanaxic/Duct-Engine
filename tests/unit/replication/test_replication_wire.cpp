#include "engine/replication/replication_wire.h"

#include <gtest/gtest.h>

#include <array>

using duct::core::SceneEntityId;
using duct::networking::NetworkEntityId;
using duct::networking::PacketReader;
using duct::networking::PacketWriter;
using duct::replication::PacketKind;

TEST(ReplicationWire, HeaderRoundTripsAndRejectsUnknownKind) {
    PacketWriter writer;
    ASSERT_TRUE(duct::replication::WriteHeader(writer, PacketKind::Snapshot).IsOk());

    PacketReader reader(writer.Bytes());
    auto kind = duct::replication::ReadHeader(reader);
    ASSERT_TRUE(kind.IsOk()) << kind.GetError().Message();
    EXPECT_EQ(kind.Unwrap(), PacketKind::Snapshot);

    const std::array<std::byte, 3> unknown{
        std::byte{0x7F}, std::byte{0x01}, std::byte{0x00}};
    PacketReader badKind(unknown);
    EXPECT_TRUE(duct::replication::ReadHeader(badKind).IsErr());
}

TEST(ReplicationWire, VersionMismatchFails) {
    const std::array<std::byte, 3> bytes{
        std::byte{0x01}, std::byte{0x02}, std::byte{0x00}};
    PacketReader reader(bytes);
    auto result = duct::replication::ReadHeader(reader);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ReplicationWire, IdsUseExplicitLittleEndianFieldOrder) {
    PacketWriter writer;
    ASSERT_TRUE(duct::replication::WriteNetworkEntityId(
                    writer, NetworkEntityId{0x11223344U}).IsOk());
    ASSERT_TRUE(duct::replication::WriteSceneEntityId(
                    writer, SceneEntityId{0x0102030405060708ULL,
                                          0x1112131415161718ULL}).IsOk());

    const std::array<std::byte, 20> expected{
        std::byte{0x44}, std::byte{0x33}, std::byte{0x22}, std::byte{0x11},
        std::byte{0x08}, std::byte{0x07}, std::byte{0x06}, std::byte{0x05},
        std::byte{0x04}, std::byte{0x03}, std::byte{0x02}, std::byte{0x01},
        std::byte{0x18}, std::byte{0x17}, std::byte{0x16}, std::byte{0x15},
        std::byte{0x14}, std::byte{0x13}, std::byte{0x12}, std::byte{0x11}};
    ASSERT_EQ(writer.Size(), expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        EXPECT_EQ(writer.Bytes()[i], expected[i]);
    }

    PacketReader reader(writer.Bytes());
    auto networkId = duct::replication::ReadNetworkEntityId(reader);
    ASSERT_TRUE(networkId.IsOk()) << networkId.GetError().Message();
    EXPECT_EQ(networkId.Unwrap(), NetworkEntityId{0x11223344U});
    auto sceneId = duct::replication::ReadSceneEntityId(reader);
    ASSERT_TRUE(sceneId.IsOk()) << sceneId.GetError().Message();
    EXPECT_EQ(sceneId.Unwrap().hi, 0x0102030405060708ULL);
    EXPECT_EQ(sceneId.Unwrap().lo, 0x1112131415161718ULL);
}

TEST(ReplicationWire, ZeroNetworkEntityIdIsRejectedAtDecodeBoundary) {
    const std::array<std::byte, 4> bytes{
        std::byte{0x00}, std::byte{0x00}, std::byte{0x00}, std::byte{0x00}};
    PacketReader reader(bytes);

    auto networkId = duct::replication::ReadNetworkEntityId(reader);
    ASSERT_TRUE(networkId.IsErr());
    EXPECT_EQ(networkId.GetError().Code(), duct::ErrorCode::InvalidData);
}
