#include "engine/replication/replication_id_map.h"

#include <gtest/gtest.h>

using duct::ecs::EntityHandle;
using duct::networking::NetworkEntityId;
using duct::replication::ReplicationIdMap;

TEST(ReplicationIdMap, AllocatesFromOneAndResolvesBothDirections) {
    ReplicationIdMap map;
    const EntityHandle entity{.index = 42, .generation = 1};

    auto id = map.Allocate(entity);
    ASSERT_TRUE(id.IsOk()) << id.GetError().Message();
    EXPECT_EQ(id.Unwrap(), NetworkEntityId{1});
    EXPECT_EQ(map.Resolve(NetworkEntityId{1}).Unwrap(), entity);
    EXPECT_EQ(map.Resolve(entity).Unwrap(), NetworkEntityId{1});
}

TEST(ReplicationIdMap, RejectsDuplicatesAndMissingLookups) {
    ReplicationIdMap map;
    const EntityHandle a{.index = 1, .generation = 1};
    const EntityHandle b{.index = 2, .generation = 1};
    ASSERT_TRUE(map.Insert(NetworkEntityId{7}, a).IsOk());

    EXPECT_EQ(map.Insert(NetworkEntityId{7}, b).GetError().Code(), duct::ErrorCode::AlreadyExists);
    EXPECT_EQ(map.Insert(NetworkEntityId{8}, a).GetError().Code(), duct::ErrorCode::AlreadyExists);
    EXPECT_EQ(map.Resolve(NetworkEntityId{99}).GetError().Code(), duct::ErrorCode::EntityNotFound);
}

TEST(ReplicationIdMap, ClearRemovesMappingsAndResetsAllocator) {
    ReplicationIdMap map;
    ASSERT_TRUE(map.Allocate(EntityHandle{.index = 1, .generation = 1}).IsOk());
    map.Clear();

    auto id = map.Allocate(EntityHandle{.index = 2, .generation = 1});
    ASSERT_TRUE(id.IsOk()) << id.GetError().Message();
    EXPECT_EQ(id.Unwrap(), NetworkEntityId{1});
    EXPECT_EQ(map.Entries().size(), 1U);
}
