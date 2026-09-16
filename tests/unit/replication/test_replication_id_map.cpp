#include "engine/replication/replication_id_map.h"

#include <gtest/gtest.h>

using duct::ecs::EntityHandle;
using duct::networking::NetworkEntityId;
using duct::replication::IdMap;

TEST(ReplicationIdMap, AllocatesFromOneAndResolvesBothDirections) {
    IdMap map;
    const EntityHandle entity{.index = 42, .generation = 1};

    auto id = map.Allocate(entity);
    ASSERT_TRUE(id.IsOk()) << id.GetError().Message();
    EXPECT_EQ(id.Unwrap(), NetworkEntityId{1});
    EXPECT_EQ(map.Resolve(NetworkEntityId{1}).Unwrap(), entity);
    EXPECT_EQ(map.Resolve(entity).Unwrap(), NetworkEntityId{1});
}

TEST(ReplicationIdMap, RejectsDuplicatesAndMissingLookups) {
    IdMap map;
    const EntityHandle a{.index = 1, .generation = 1};
    const EntityHandle b{.index = 2, .generation = 1};
    ASSERT_TRUE(map.Insert(NetworkEntityId{7}, a).IsOk());

    EXPECT_EQ(map.Insert(NetworkEntityId{7}, b).GetError().Code(), duct::ErrorCode::AlreadyExists);
    EXPECT_EQ(map.Insert(NetworkEntityId{8}, a).GetError().Code(), duct::ErrorCode::AlreadyExists);
    EXPECT_EQ(map.Resolve(NetworkEntityId{99}).GetError().Code(), duct::ErrorCode::EntityNotFound);
}

TEST(ReplicationIdMap, ClearRemovesMappingsAndResetsAllocator) {
    IdMap map;
    const EntityHandle entity{.index = 1, .generation = 1};
    ASSERT_TRUE(map.Allocate(entity).IsOk());
    ASSERT_TRUE(map.Insert(NetworkEntityId{100}, EntityHandle{.index = 2, .generation = 1}).IsOk());
    ASSERT_EQ(map.Entries().size(), 2U);

    map.Clear();

    EXPECT_TRUE(map.Entries().empty());
    EXPECT_EQ(map.Resolve(NetworkEntityId{1}).GetError().Code(), duct::ErrorCode::EntityNotFound);
    EXPECT_EQ(map.Resolve(NetworkEntityId{100}).GetError().Code(), duct::ErrorCode::EntityNotFound);
    EXPECT_EQ(map.Resolve(entity).GetError().Code(), duct::ErrorCode::EntityNotFound);

    // Clear resets the allocator, so the next session reuses ids from 1.
    auto reused = map.Allocate(entity);
    ASSERT_TRUE(reused.IsOk()) << reused.GetError().Message();
    EXPECT_EQ(reused.Unwrap(), NetworkEntityId{1});
    EXPECT_EQ(map.Resolve(entity).Unwrap(), NetworkEntityId{1});
    EXPECT_EQ(map.Entries().size(), 1U);
}
