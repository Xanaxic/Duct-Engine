#include "engine/ecs/world.h"
#include "engine/networking/packet_writer.h"
#include "engine/replication/announce.h"
#include "engine/replication/replication_wire.h"

#include <gtest/gtest.h>

#include <limits>
#include <vector>

using duct::core::SceneEntityId;
using duct::ecs::World;
using duct::networking::NetworkEntityId;
using duct::networking::PacketWriter;
using duct::replication::AnnounceEntry;
using duct::replication::IdMap;

TEST(ReplicationAnnounce, EncodeDecodeRoundTripAndGoldenBytes) {
    const AnnounceEntry entry{.networkId = NetworkEntityId{0x11223344U},
                              .sceneId =
                                  SceneEntityId{0x0102030405060708ULL, 0x1112131415161718ULL}};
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
    duct::scene::World sceneWorld(world);
    const SceneEntityId id{0x1234ULL, 0x5678ULL};
    auto entity = sceneWorld.CreateEntityWithId(id);
    ASSERT_TRUE(entity.IsOk()) << entity.GetError().Message();

    const AnnounceEntry entry{.networkId = NetworkEntityId{9}, .sceneId = id};
    auto bytes = duct::replication::EncodeAnnounce(std::span<const AnnounceEntry>{&entry, 1});
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();

    IdMap idMap;
    ASSERT_TRUE(duct::replication::ApplyAnnounce(bytes.Unwrap(), sceneWorld, idMap).IsOk());
    EXPECT_EQ(idMap.Resolve(NetworkEntityId{9}).Unwrap(), entity.Unwrap());
}

TEST(ReplicationAnnounce, UnknownSceneIdFailsEntityNotFound) {
    World world;
    duct::scene::World sceneWorld(world);
    const AnnounceEntry entry{.networkId = NetworkEntityId{9},
                              .sceneId = SceneEntityId{0x1ULL, 0x2ULL}};
    auto bytes = duct::replication::EncodeAnnounce(std::span<const AnnounceEntry>{&entry, 1});
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();

    IdMap idMap;
    auto result = duct::replication::ApplyAnnounce(bytes.Unwrap(), sceneWorld, idMap);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::EntityNotFound);
}

TEST(ReplicationAnnounce, ReapplyingSameAnnounceFailsAlreadyExists) {
    World world;
    duct::scene::World sceneWorld(world);
    const SceneEntityId id{0x1234ULL, 0x5678ULL};
    auto entity = sceneWorld.CreateEntityWithId(id);
    ASSERT_TRUE(entity.IsOk()) << entity.GetError().Message();

    const AnnounceEntry entry{.networkId = NetworkEntityId{9}, .sceneId = id};
    auto bytes = duct::replication::EncodeAnnounce(std::span<const AnnounceEntry>{&entry, 1});
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();

    IdMap idMap;
    ASSERT_TRUE(duct::replication::ApplyAnnounce(bytes.Unwrap(), sceneWorld, idMap).IsOk());

    auto replay = duct::replication::ApplyAnnounce(bytes.Unwrap(), sceneWorld, idMap);
    ASSERT_TRUE(replay.IsErr());
    EXPECT_EQ(replay.GetError().Code(), duct::ErrorCode::AlreadyExists);
    EXPECT_EQ(idMap.Resolve(NetworkEntityId{9}).Unwrap(), entity.Unwrap());
}

TEST(ReplicationAnnounce, DuplicateNetworkIdInPacketFailsAlreadyExists) {
    World world;
    duct::scene::World sceneWorld(world);
    const SceneEntityId firstId{0x1ULL, 0x1ULL};
    const SceneEntityId secondId{0x2ULL, 0x2ULL};
    ASSERT_TRUE(sceneWorld.CreateEntityWithId(firstId).IsOk());
    ASSERT_TRUE(sceneWorld.CreateEntityWithId(secondId).IsOk());

    const AnnounceEntry entries[] = {
        AnnounceEntry{.networkId = NetworkEntityId{5}, .sceneId = firstId},
        AnnounceEntry{.networkId = NetworkEntityId{5}, .sceneId = secondId},
    };
    auto bytes = duct::replication::EncodeAnnounce(entries);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();

    IdMap idMap;
    auto result = duct::replication::ApplyAnnounce(bytes.Unwrap(), sceneWorld, idMap);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::AlreadyExists);
    EXPECT_TRUE(idMap.Entries().empty());
}

TEST(ReplicationAnnounce, DuplicateSceneIdInPacketFailsAlreadyExists) {
    World world;
    duct::scene::World sceneWorld(world);
    const SceneEntityId id{0x3ULL, 0x3ULL};
    ASSERT_TRUE(sceneWorld.CreateEntityWithId(id).IsOk());

    const AnnounceEntry entries[] = {
        AnnounceEntry{.networkId = NetworkEntityId{5}, .sceneId = id},
        AnnounceEntry{.networkId = NetworkEntityId{6}, .sceneId = id},
    };
    auto bytes = duct::replication::EncodeAnnounce(entries);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();

    IdMap idMap;
    auto result = duct::replication::ApplyAnnounce(bytes.Unwrap(), sceneWorld, idMap);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::AlreadyExists);
    EXPECT_TRUE(idMap.Entries().empty());
}

TEST(ReplicationAnnounce, EmptyAnnouncePacketIsValidNoOp) {
    World world;
    duct::scene::World sceneWorld(world);

    auto bytes = duct::replication::EncodeAnnounce({});
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();
    EXPECT_EQ(bytes.Unwrap().size(), 7U); // header + zero entry count

    auto decoded = duct::replication::DecodeAnnounce(bytes.Unwrap());
    ASSERT_TRUE(decoded.IsOk()) << decoded.GetError().Message();
    EXPECT_TRUE(decoded.Unwrap().empty());

    IdMap idMap;
    EXPECT_TRUE(duct::replication::ApplyAnnounce(bytes.Unwrap(), sceneWorld, idMap).IsOk());
    EXPECT_TRUE(idMap.Entries().empty());
}

TEST(ReplicationAnnounce, EmptyPacketBytesFailDecode) {
    auto result = duct::replication::DecodeAnnounce({});
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ReplicationAnnounce, TruncatedAndTrailingBytesFail) {
    World world;
    duct::scene::World sceneWorld(world);
    const SceneEntityId id{0x1234ULL, 0x5678ULL};
    ASSERT_TRUE(sceneWorld.CreateEntityWithId(id).IsOk());

    const AnnounceEntry entry{.networkId = NetworkEntityId{9}, .sceneId = id};
    auto bytes = duct::replication::EncodeAnnounce(std::span<const AnnounceEntry>{&entry, 1});
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();
    auto data = bytes.Unwrap();

    auto truncated = data;
    truncated.pop_back();
    auto truncatedResult = duct::replication::DecodeAnnounce(truncated);
    ASSERT_TRUE(truncatedResult.IsErr());
    EXPECT_EQ(truncatedResult.GetError().Code(), duct::ErrorCode::InvalidData);

    data.push_back(std::byte{0});
    auto trailingResult = duct::replication::DecodeAnnounce(data);
    ASSERT_TRUE(trailingResult.IsErr());
    EXPECT_EQ(trailingResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ReplicationAnnounce, OversizedPacketRejectedBeforeDecode) {
    const std::vector<std::byte> oversized(duct::networking::kMaxPacketBytes + 1, std::byte{0});
    auto result = duct::replication::DecodeAnnounce(oversized);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    // The size guard runs before the header decode: all-zero bytes would
    // otherwise fail with a wire version or packet kind message.
    EXPECT_EQ(result.GetError().Message(), "Announce packet exceeds maximum size");
}

TEST(ReplicationAnnounce, ApplyIsAtomicWhenLaterEntryFails) {
    World world;
    duct::scene::World sceneWorld(world);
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

    IdMap idMap;
    auto result = duct::replication::ApplyAnnounce(bytes.Unwrap(), sceneWorld, idMap);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::EntityNotFound);
    EXPECT_TRUE(idMap.Resolve(NetworkEntityId{1}).IsErr());
}

TEST(ReplicationAnnounce, ExcessiveEntryCountFailsBeforeReserve) {
    PacketWriter writer;
    ASSERT_TRUE(
        duct::replication::WriteHeader(writer, duct::replication::PacketKind::Announce).IsOk());
    ASSERT_TRUE(writer.WriteU32(std::numeric_limits<std::uint32_t>::max()).IsOk());

    auto result = duct::replication::DecodeAnnounce(writer.Bytes());
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}
