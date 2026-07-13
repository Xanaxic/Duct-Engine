#include "engine/replication/announce.h"
#include "engine/ecs/world.h"
#include "engine/networking/packet_writer.h"
#include "engine/replication/replication_wire.h"

#include <gtest/gtest.h>

#include <limits>

using duct::core::SceneEntityId;
using duct::ecs::World;
using duct::networking::NetworkEntityId;
using duct::networking::PacketWriter;
using duct::replication::AnnounceEntry;
using duct::replication::ReplicationIdMap;
using duct::scene::SceneWorld;

TEST(ReplicationAnnounce, EncodeDecodeRoundTripAndGoldenBytes) {
    const AnnounceEntry entry{.networkId = NetworkEntityId{0x11223344U},
                              .sceneId = SceneEntityId{0x0102030405060708ULL,
                                                       0x1112131415161718ULL}};
    auto bytes = duct::replication::EncodeAnnounce(std::span<const AnnounceEntry>{&entry, 1});
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();

    const auto data = bytes.Unwrap();
    ASSERT_EQ(data.size(), 27U);
    EXPECT_EQ(data[0], std::byte{0x01}); // Announce
    EXPECT_EQ(data[1], std::byte{0x01}); // version lo
    EXPECT_EQ(data[2], std::byte{0x00}); // version hi
    EXPECT_EQ(data[3], std::byte{0x01}); // entry count
    EXPECT_EQ(data[7], std::byte{0x44}); // NetworkEntityId little-endian starts here

    auto decoded = duct::replication::DecodeAnnounce(data);
    ASSERT_TRUE(decoded.IsOk()) << decoded.GetError().Message();
    ASSERT_EQ(decoded.Unwrap().size(), 1U);
    EXPECT_EQ(decoded.Unwrap()[0].networkId, entry.networkId);
    EXPECT_EQ(decoded.Unwrap()[0].sceneId, entry.sceneId);
}

TEST(ReplicationAnnounce, ApplyResolvesSceneIdThroughSceneWorld) {
    World world;
    SceneWorld sceneWorld(world);
    const SceneEntityId id{0x1234ULL, 0x5678ULL};
    auto entity = sceneWorld.CreateEntityWithId(id);
    ASSERT_TRUE(entity.IsOk()) << entity.GetError().Message();

    const AnnounceEntry entry{.networkId = NetworkEntityId{9}, .sceneId = id};
    auto bytes = duct::replication::EncodeAnnounce(std::span<const AnnounceEntry>{&entry, 1});
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();

    ReplicationIdMap idMap;
    ASSERT_TRUE(duct::replication::ApplyAnnounce(bytes.Unwrap(), sceneWorld, idMap).IsOk());
    EXPECT_EQ(idMap.Resolve(NetworkEntityId{9}).Unwrap(), entity.Unwrap());
}

TEST(ReplicationAnnounce, UnknownSceneIdFailsEntityNotFound) {
    World world;
    SceneWorld sceneWorld(world);
    const AnnounceEntry entry{.networkId = NetworkEntityId{9},
                              .sceneId = SceneEntityId{0x1ULL, 0x2ULL}};
    auto bytes = duct::replication::EncodeAnnounce(std::span<const AnnounceEntry>{&entry, 1});
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();

    ReplicationIdMap idMap;
    auto result = duct::replication::ApplyAnnounce(bytes.Unwrap(), sceneWorld, idMap);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::EntityNotFound);
}

TEST(ReplicationAnnounce, ApplyIsAtomicWhenLaterEntryFails) {
    World world;
    SceneWorld sceneWorld(world);
    const SceneEntityId knownId{0x1234ULL, 0x5678ULL};
    auto entity = sceneWorld.CreateEntityWithId(knownId);
    ASSERT_TRUE(entity.IsOk()) << entity.GetError().Message();

    const AnnounceEntry entries[] = {
        AnnounceEntry{.networkId = NetworkEntityId{1}, .sceneId = knownId},
        AnnounceEntry{.networkId = NetworkEntityId{2},
                      .sceneId = SceneEntityId{0xBADULL, 0xCAFEULL}},
    };
    auto bytes = duct::replication::EncodeAnnounce(entries);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();

    ReplicationIdMap idMap;
    auto result = duct::replication::ApplyAnnounce(bytes.Unwrap(), sceneWorld, idMap);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::EntityNotFound);
    EXPECT_TRUE(idMap.Resolve(NetworkEntityId{1}).IsErr());
}

TEST(ReplicationAnnounce, ExcessiveEntryCountFailsBeforeReserve) {
    PacketWriter writer;
    ASSERT_TRUE(duct::replication::WriteHeader(writer, duct::replication::PacketKind::Announce)
                    .IsOk());
    ASSERT_TRUE(writer.WriteU32(std::numeric_limits<std::uint32_t>::max()).IsOk());

    auto result = duct::replication::DecodeAnnounce(writer.Bytes());
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}
