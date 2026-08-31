#include "engine/core/identity/scene_entity_id.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/scene_unknown_component_store.h"
#include "engine/scene/scene_world.h"

#include <cstdint>
#include <gtest/gtest.h>
#include <utility>

namespace {

using namespace duct;

auto MakeRecord(std::uint64_t typeHash, std::uint32_t schemaVersion, std::vector<std::byte> payload)
    -> scene::UnknownComponentRecord {
    return scene::UnknownComponentRecord{
        .typeHash = typeHash,
        .schemaVersion = schemaVersion,
        .payload = std::move(payload),
    };
}

TEST(SceneUnknownComponentStore, InstalledBySceneWorldConstruction) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto storeResult = world.GetSingleton<scene::SceneUnknownComponentStore>();
    ASSERT_TRUE(storeResult.IsOk());
    EXPECT_TRUE(storeResult.Unwrap().get().byEntity.empty());
}

TEST(SceneUnknownComponentStore, HasAndGetUnknownComponents) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto id = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(id.has_value());

    auto storeResult = world.GetSingleton<scene::SceneUnknownComponentStore>();
    ASSERT_TRUE(storeResult.IsOk());
    auto& store = storeResult.Unwrap().get();
    store.byEntity[id.value()].push_back(MakeRecord(0x1234U, 3U, {std::byte{1}, std::byte{2}}));
    store.byEntity[id.value()].push_back(MakeRecord(0xABCDU, 1U, {std::byte{9}}));

    EXPECT_TRUE(sceneWorld.HasUnknownComponents(id.value()));
    auto records = sceneWorld.GetUnknownComponents(id.value());
    ASSERT_EQ(records.size(), 2u);
    EXPECT_EQ(records[0].typeHash, 0x1234U);
    EXPECT_EQ(records[0].schemaVersion, 3u);
    ASSERT_EQ(records[0].payload.size(), 2u);
    EXPECT_EQ(records[0].payload[0], std::byte{1});
    EXPECT_EQ(records[0].payload[1], std::byte{2});
    EXPECT_EQ(records[1].typeHash, 0xABCDU);

    EXPECT_FALSE(sceneWorld.HasUnknownComponents(core::SceneEntityId{1, 2}));
    EXPECT_TRUE(sceneWorld.GetUnknownComponents(core::SceneEntityId{1, 2}).empty());
}

TEST(SceneUnknownComponentStore, DestroyEntityClearsOwnUnknownRecords) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto id = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(id.has_value());

    auto storeResult = world.GetSingleton<scene::SceneUnknownComponentStore>();
    ASSERT_TRUE(storeResult.IsOk());
    storeResult.Unwrap().get().byEntity[id.value()].push_back(MakeRecord(0x99U, 2U, {}));

    ASSERT_TRUE(sceneWorld.DestroyEntity(entity).IsOk());
    EXPECT_FALSE(sceneWorld.HasUnknownComponents(id.value()));
}

TEST(SceneUnknownComponentStore, DestroyEntityClearsSubtreeUnknownRecords) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    auto parent = sceneWorld.CreateEntity().Unwrap();
    auto child = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetParent(child, parent).IsOk());
    const auto parentId = sceneWorld.GetSceneId(parent);
    const auto childId = sceneWorld.GetSceneId(child);
    ASSERT_TRUE(parentId.has_value());
    ASSERT_TRUE(childId.has_value());

    auto storeResult = world.GetSingleton<scene::SceneUnknownComponentStore>();
    ASSERT_TRUE(storeResult.IsOk());
    auto& store = storeResult.Unwrap().get();
    store.byEntity[parentId.value()].push_back(MakeRecord(0x11U, 1U, {}));
    store.byEntity[childId.value()].push_back(MakeRecord(0x22U, 1U, {}));

    ASSERT_TRUE(sceneWorld.DestroyEntity(parent).IsOk());
    EXPECT_FALSE(sceneWorld.HasUnknownComponents(parentId.value()));
    EXPECT_FALSE(sceneWorld.HasUnknownComponents(childId.value()));
}

TEST(SceneUnknownComponentStore, RecordsSurviveWorldMoveAssign) {
    // World move-assign (scene switching) must carry the store along.
    ecs::World loadedWorld;
    scene::SceneWorld loadedSceneWorld(loadedWorld);
    auto entity = loadedSceneWorld.CreateEntity().Unwrap();
    const auto id = loadedSceneWorld.GetSceneId(entity);
    ASSERT_TRUE(id.has_value());

    auto storeResult = loadedWorld.GetSingleton<scene::SceneUnknownComponentStore>();
    ASSERT_TRUE(storeResult.IsOk());
    storeResult.Unwrap().get().byEntity[id.value()].push_back(MakeRecord(0x77U, 1U, {}));

    ecs::World liveWorld;
    scene::SceneWorld liveSceneWorld(liveWorld);
    liveWorld = std::move(loadedWorld);

    EXPECT_TRUE(liveSceneWorld.HasUnknownComponents(id.value()));
    auto records = liveSceneWorld.GetUnknownComponents(id.value());
    ASSERT_EQ(records.size(), 1u);
    EXPECT_EQ(records[0].typeHash, 0x77U);
}

} // namespace
