#include "engine/networking/packet_writer.h"
#include "engine/replication/apply.h"
#include "engine/replication/capture.h"
#include "engine/replication/replication_component_set.h"
#include "engine/replication/replication_id_map.h"
#include "engine/replication/replication_schema.h"
#include "engine/replication/snapshot.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/serialization/reflection_registry.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <vector>

using duct::core::SceneEntityId;
using duct::core::TypeRegistry;
using duct::ecs::World;
using duct::math::float3;
using duct::math::Quat;
using duct::networking::NetworkEntityId;
using duct::networking::NetworkTick;
using duct::replication::ComponentSet;
using duct::replication::IdMap;
using duct::replication::SnapshotComponentPayload;
using duct::replication::SnapshotEntityPayload;
using duct::replication::SnapshotPayload;
using duct::scene::ComputeWorldTransforms;
using duct::scene::LocalToWorld;
using duct::scene::Transform;
using duct::scene::TransformDirty;
using duct::scene::TransformDirtyQueue;
using duct::serial::ReflectionRegistry;

namespace {

struct ReplicationFixture {
    TypeRegistry typeRegistry;
    ReflectionRegistry reflection{typeRegistry};
    ComponentSet componentSet;
    duct::replication::Schema schema;

    ReplicationFixture() {
        auto regResult = Transform::RegisterReflection(reflection);
        EXPECT_TRUE(regResult.IsOk());
        auto setResult = componentSet.RegisterComponent<Transform>();
        EXPECT_TRUE(setResult.IsOk());
        auto schemaResult = duct::replication::BuildSchema(typeRegistry, componentSet);
        EXPECT_TRUE(schemaResult.IsOk()) << schemaResult.GetError().Message();
        schema = schemaResult.Unwrap();
    }
};

// Encode a transform component payload in schema order: position (Float3) then
// rotation (Quat), matching the replicated property selection.
[[nodiscard]] auto MakeTransformPayload(float3 position, Quat rotation) -> std::vector<std::byte> {
    duct::networking::PacketWriter writer;
    EXPECT_TRUE(writer.WriteF32(position.x).IsOk());
    EXPECT_TRUE(writer.WriteF32(position.y).IsOk());
    EXPECT_TRUE(writer.WriteF32(position.z).IsOk());
    EXPECT_TRUE(writer.WriteF32(rotation.x).IsOk());
    EXPECT_TRUE(writer.WriteF32(rotation.y).IsOk());
    EXPECT_TRUE(writer.WriteF32(rotation.z).IsOk());
    EXPECT_TRUE(writer.WriteF32(rotation.w).IsOk());
    const auto bytes = writer.Bytes();
    return std::vector<std::byte>{bytes.begin(), bytes.end()};
}

} // namespace

TEST(ReplicationCaptureApply, CapturesAndAppliesTransformWithoutReplicatingScale) {
    ReplicationFixture fixture;

    World hostWorld;
    duct::scene::World hostScene(hostWorld);
    World clientWorld;
    duct::scene::World clientScene(clientWorld);
    const SceneEntityId sceneId{0x100ULL, 0x200ULL};
    auto hostEntity = hostScene.CreateEntityWithId(sceneId);
    auto clientEntity = clientScene.CreateEntityWithId(sceneId);
    ASSERT_TRUE(hostEntity.IsOk()) << hostEntity.GetError().Message();
    ASSERT_TRUE(clientEntity.IsOk()) << clientEntity.GetError().Message();

    auto& hostTransform = hostWorld.GetComponent<Transform>(hostEntity.Unwrap()).Unwrap().get();
    hostTransform.position = float3{4.0F, 5.0F, 6.0F};
    hostTransform.rotation = Quat{0.1F, 0.2F, 0.3F, 0.4F};
    hostTransform.scale = float3{8.0F, 8.0F, 8.0F};
    auto& clientTransform =
        clientWorld.GetComponent<Transform>(clientEntity.Unwrap()).Unwrap().get();
    clientTransform.scale = float3{2.0F, 3.0F, 4.0F};

    IdMap hostIds;
    ASSERT_TRUE(hostIds.Insert(NetworkEntityId{1}, hostEntity.Unwrap()).IsOk());
    auto snapshot = duct::replication::CaptureSnapshot(
        hostWorld, fixture.schema, fixture.componentSet, hostIds, NetworkTick{10});
    ASSERT_TRUE(snapshot.IsOk()) << snapshot.GetError().Message();
    ASSERT_EQ(snapshot.Unwrap().entities.size(), 1U);
    ASSERT_EQ(snapshot.Unwrap().entities[0].components.size(), 1U);

    auto bytes = duct::replication::EncodeSnapshot(snapshot.Unwrap());
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();

    IdMap clientIds;
    ASSERT_TRUE(clientIds.Insert(NetworkEntityId{1}, clientEntity.Unwrap()).IsOk());
    ASSERT_TRUE(duct::replication::ApplySnapshot(bytes.Unwrap(), clientWorld, fixture.schema,
                                                 fixture.componentSet, clientIds)
                    .IsOk());

    auto appliedResult = clientWorld.GetComponent<Transform>(clientEntity.Unwrap());
    ASSERT_TRUE(appliedResult.IsOk());
    const auto& applied = appliedResult.Unwrap().get();
    EXPECT_FLOAT_EQ(applied.position.x, 4.0F);
    EXPECT_FLOAT_EQ(applied.position.y, 5.0F);
    EXPECT_FLOAT_EQ(applied.position.z, 6.0F);
    EXPECT_FLOAT_EQ(applied.rotation.w, 0.4F);
    EXPECT_FLOAT_EQ(applied.scale.x, 2.0F);

    ComputeWorldTransforms compute(clientWorld);
    compute.OnUpdate();
    auto localToWorldResult = clientWorld.GetComponent<LocalToWorld>(clientEntity.Unwrap());
    ASSERT_TRUE(localToWorldResult.IsOk());
    const auto& ltw = localToWorldResult.Unwrap().get();
    EXPECT_FLOAT_EQ(ltw.matrix.GetTranslation().x, 4.0F);
}

TEST(ReplicationCaptureApply, MissingAnnounceMappingFailsEntityNotFound) {
    ReplicationFixture fixture;
    World clientWorld;
    IdMap emptyIds;
    duct::replication::SnapshotPayload snapshot;
    snapshot.tick = NetworkTick{1};
    snapshot.entities.push_back({.networkId = NetworkEntityId{99}, .components = {}});
    auto bytes = duct::replication::EncodeSnapshot(snapshot);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();

    auto result = duct::replication::ApplySnapshot(bytes.Unwrap(), clientWorld, fixture.schema,
                                                   fixture.componentSet, emptyIds);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::EntityNotFound);
}

TEST(ReplicationCaptureApply, MalformedPayloadDoesNotPartiallyMutateComponent) {
    ReplicationFixture fixture;
    ASSERT_EQ(fixture.schema.Components().size(), 1U);
    const auto& componentSchema = fixture.schema.Components()[0];

    World clientWorld;
    duct::scene::World clientScene(clientWorld);
    auto entity = clientScene.CreateEntityWithId(SceneEntityId{10, 20});
    ASSERT_TRUE(entity.IsOk()) << entity.GetError().Message();

    auto& transform = clientWorld.GetComponent<Transform>(entity.Unwrap()).Unwrap().get();
    transform.position = float3{1.0F, 2.0F, 3.0F};
    transform.rotation = Quat::Identity();

    IdMap clientIds;
    ASSERT_TRUE(clientIds.Insert(NetworkEntityId{7}, entity.Unwrap()).IsOk());

    SnapshotPayload snapshot;
    snapshot.tick = NetworkTick{1};
    snapshot.entities.push_back(SnapshotEntityPayload{
        .networkId = NetworkEntityId{7},
        .components = {SnapshotComponentPayload{
            .typeHash = componentSchema.typeHash,
            .schemaHash = componentSchema.schemaHash,
            .payload =
                {
                    std::byte{0x00},
                    std::byte{0x00},
                    std::byte{0x80},
                    std::byte{0x40},
                    std::byte{0x00},
                    std::byte{0x00},
                    std::byte{0xA0},
                    std::byte{0x40},
                    std::byte{0x00},
                    std::byte{0x00},
                    std::byte{0xC0},
                    std::byte{0x40},
                },
        }},
    });
    auto bytes = duct::replication::EncodeSnapshot(snapshot);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();

    auto result = duct::replication::ApplySnapshot(bytes.Unwrap(), clientWorld, fixture.schema,
                                                   fixture.componentSet, clientIds);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);

    auto afterResult = clientWorld.GetComponent<Transform>(entity.Unwrap());
    ASSERT_TRUE(afterResult.IsOk());
    const auto& after = afterResult.Unwrap().get();
    EXPECT_FLOAT_EQ(after.position.x, 1.0F);
    EXPECT_FLOAT_EQ(after.position.y, 2.0F);
    EXPECT_FLOAT_EQ(after.position.z, 3.0F);
}

TEST(ReplicationCaptureApply, EmptyComponentPayloadFailsInvalidData) {
    ReplicationFixture fixture;
    const auto& componentSchema = fixture.schema.Components()[0];

    World clientWorld;
    duct::scene::World clientScene(clientWorld);
    auto entity = clientScene.CreateEntityWithId(SceneEntityId{0x11ULL, 0x22ULL});
    ASSERT_TRUE(entity.IsOk()) << entity.GetError().Message();

    IdMap clientIds;
    ASSERT_TRUE(clientIds.Insert(NetworkEntityId{3}, entity.Unwrap()).IsOk());

    SnapshotPayload snapshot;
    snapshot.tick = NetworkTick{1};
    snapshot.entities.push_back(SnapshotEntityPayload{
        .networkId = NetworkEntityId{3},
        .components = {SnapshotComponentPayload{
            .typeHash = componentSchema.typeHash,
            .schemaHash = componentSchema.schemaHash,
            .payload = {},
        }},
    });
    auto bytes = duct::replication::EncodeSnapshot(snapshot);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();

    auto result = duct::replication::ApplySnapshot(bytes.Unwrap(), clientWorld, fixture.schema,
                                                   fixture.componentSet, clientIds);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ReplicationCaptureApply, SchemaHashMismatchFailsInvalidData) {
    ReplicationFixture fixture;
    const auto& componentSchema = fixture.schema.Components()[0];

    World clientWorld;
    duct::scene::World clientScene(clientWorld);
    auto entity = clientScene.CreateEntityWithId(SceneEntityId{0x21ULL, 0x22ULL});
    ASSERT_TRUE(entity.IsOk()) << entity.GetError().Message();

    IdMap clientIds;
    ASSERT_TRUE(clientIds.Insert(NetworkEntityId{4}, entity.Unwrap()).IsOk());

    SnapshotPayload snapshot;
    snapshot.tick = NetworkTick{1};
    snapshot.entities.push_back(SnapshotEntityPayload{
        .networkId = NetworkEntityId{4},
        .components = {SnapshotComponentPayload{
            .typeHash = componentSchema.typeHash,
            .schemaHash = componentSchema.schemaHash ^ 1ULL,
            .payload = MakeTransformPayload(float3{1.0F, 2.0F, 3.0F}, Quat::Identity()),
        }},
    });
    auto bytes = duct::replication::EncodeSnapshot(snapshot);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();

    auto result = duct::replication::ApplySnapshot(bytes.Unwrap(), clientWorld, fixture.schema,
                                                   fixture.componentSet, clientIds);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ReplicationCaptureApply, UnknownComponentTypeLeavesEarlierComponentUnchanged) {
    ReplicationFixture fixture;
    const auto& componentSchema = fixture.schema.Components()[0];

    World clientWorld;
    duct::scene::World clientScene(clientWorld);
    auto entity = clientScene.CreateEntityWithId(SceneEntityId{0x31ULL, 0x32ULL});
    ASSERT_TRUE(entity.IsOk()) << entity.GetError().Message();

    auto& transform = clientWorld.GetComponent<Transform>(entity.Unwrap()).Unwrap().get();
    transform.position = float3{9.0F, 9.0F, 9.0F};

    // Scene creation already marked the entity dirty; clear that baseline so the
    // failed apply below is the only possible source of a new dirty mark.
    auto& dirtyQueue = clientWorld.GetSingleton<TransformDirtyQueue>().Unwrap().get();
    dirtyQueue.entities.clear();
    dirtyQueue.queued.clear();
    clientWorld.GetComponent<TransformDirty>(entity.Unwrap()).Unwrap().get().value = false;

    IdMap clientIds;
    ASSERT_TRUE(clientIds.Insert(NetworkEntityId{5}, entity.Unwrap()).IsOk());

    SnapshotPayload snapshot;
    snapshot.tick = NetworkTick{1};
    snapshot.entities.push_back(SnapshotEntityPayload{
        .networkId = NetworkEntityId{5},
        .components =
            {
                SnapshotComponentPayload{
                    .typeHash = componentSchema.typeHash,
                    .schemaHash = componentSchema.schemaHash,
                    .payload = MakeTransformPayload(float3{1.0F, 2.0F, 3.0F}, Quat::Identity()),
                },
                SnapshotComponentPayload{
                    .typeHash = 0xDEADBEEFDEADBEEFULL,
                    .schemaHash = 0,
                    .payload = {},
                },
            },
    });
    auto bytes = duct::replication::EncodeSnapshot(snapshot);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();

    auto result = duct::replication::ApplySnapshot(bytes.Unwrap(), clientWorld, fixture.schema,
                                                   fixture.componentSet, clientIds);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::ComponentTypeNotFound);

    // The first component was already decoded but must not have been written or
    // marked dirty: staging discards it when a later component fails.
    EXPECT_FLOAT_EQ(transform.position.x, 9.0F);
    EXPECT_FLOAT_EQ(transform.position.y, 9.0F);
    EXPECT_FLOAT_EQ(transform.position.z, 9.0F);
    EXPECT_FALSE(clientWorld.GetComponent<TransformDirty>(entity.Unwrap()).Unwrap().get().value);
    EXPECT_TRUE(dirtyQueue.entities.empty());
    EXPECT_TRUE(dirtyQueue.queued.empty());
}

TEST(ReplicationCaptureApply, LaterEntityFailureLeavesEarlierEntityUnchanged) {
    ReplicationFixture fixture;
    const auto& componentSchema = fixture.schema.Components()[0];

    World clientWorld;
    duct::scene::World clientScene(clientWorld);
    auto entity = clientScene.CreateEntityWithId(SceneEntityId{0x41ULL, 0x42ULL});
    ASSERT_TRUE(entity.IsOk()) << entity.GetError().Message();

    auto& transform = clientWorld.GetComponent<Transform>(entity.Unwrap()).Unwrap().get();
    transform.position = float3{7.0F, 7.0F, 7.0F};

    // Scene creation already marked the entity dirty; clear that baseline so the
    // failed apply below is the only possible source of a new dirty mark.
    auto& dirtyQueue = clientWorld.GetSingleton<TransformDirtyQueue>().Unwrap().get();
    dirtyQueue.entities.clear();
    dirtyQueue.queued.clear();
    clientWorld.GetComponent<TransformDirty>(entity.Unwrap()).Unwrap().get().value = false;

    IdMap clientIds;
    ASSERT_TRUE(clientIds.Insert(NetworkEntityId{1}, entity.Unwrap()).IsOk());

    SnapshotPayload snapshot;
    snapshot.tick = NetworkTick{1};
    snapshot.entities.push_back(SnapshotEntityPayload{
        .networkId = NetworkEntityId{1},
        .components = {SnapshotComponentPayload{
            .typeHash = componentSchema.typeHash,
            .schemaHash = componentSchema.schemaHash,
            .payload = MakeTransformPayload(float3{1.0F, 2.0F, 3.0F}, Quat::Identity()),
        }},
    });
    snapshot.entities.push_back(SnapshotEntityPayload{
        .networkId = NetworkEntityId{99},
        .components = {},
    });
    auto bytes = duct::replication::EncodeSnapshot(snapshot);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();

    auto result = duct::replication::ApplySnapshot(bytes.Unwrap(), clientWorld, fixture.schema,
                                                   fixture.componentSet, clientIds);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::EntityNotFound);

    // The first entity resolved and decoded, but the unmapped second entity must
    // not leave it half-applied or dirty.
    EXPECT_FLOAT_EQ(transform.position.x, 7.0F);
    EXPECT_FLOAT_EQ(transform.position.y, 7.0F);
    EXPECT_FLOAT_EQ(transform.position.z, 7.0F);
    EXPECT_FALSE(clientWorld.GetComponent<TransformDirty>(entity.Unwrap()).Unwrap().get().value);
    EXPECT_TRUE(dirtyQueue.entities.empty());
    EXPECT_TRUE(dirtyQueue.queued.empty());
}

TEST(ReplicationCaptureApply, MissingTransformDirtyTargetFailsStagingWithoutWrites) {
    ReplicationFixture fixture;
    const auto& componentSchema = fixture.schema.Components()[0];

    // A bare World has no TransformDirty component and no TransformDirtyQueue
    // singleton; only scene::World creates them. ApplySnapshot must reject the
    // Transform write during staging, before writing any value or dirty mark.
    World clientWorld;
    const auto entity = clientWorld.CreateEntity();
    auto transformResult = clientWorld.AddComponent<Transform>(entity);
    ASSERT_TRUE(transformResult.IsOk()) << transformResult.GetError().Message();
    auto& transform = transformResult.Unwrap().get();
    transform.position = float3{5.0F, 6.0F, 7.0F};
    transform.rotation = Quat::Identity();

    IdMap clientIds;
    ASSERT_TRUE(clientIds.Insert(NetworkEntityId{8}, entity).IsOk());

    SnapshotPayload snapshot;
    snapshot.tick = NetworkTick{1};
    snapshot.entities.push_back(SnapshotEntityPayload{
        .networkId = NetworkEntityId{8},
        .components = {SnapshotComponentPayload{
            .typeHash = componentSchema.typeHash,
            .schemaHash = componentSchema.schemaHash,
            .payload = MakeTransformPayload(float3{1.0F, 2.0F, 3.0F}, Quat::Identity()),
        }},
    });
    auto bytes = duct::replication::EncodeSnapshot(snapshot);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();

    auto result = duct::replication::ApplySnapshot(bytes.Unwrap(), clientWorld, fixture.schema,
                                                   fixture.componentSet, clientIds);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::ComponentRequired);
    EXPECT_EQ(result.GetError().Message(), "TransformDirty component required");

    EXPECT_FLOAT_EQ(transform.position.x, 5.0F);
    EXPECT_FLOAT_EQ(transform.position.y, 6.0F);
    EXPECT_FLOAT_EQ(transform.position.z, 7.0F);
    EXPECT_EQ(clientWorld.TryGetComponent<TransformDirty>(entity), nullptr);
    EXPECT_TRUE(clientWorld.GetSingleton<TransformDirtyQueue>().IsErr());
}
