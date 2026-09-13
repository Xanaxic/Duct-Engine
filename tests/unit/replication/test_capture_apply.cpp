#include "engine/replication/apply.h"
#include "engine/replication/capture.h"
#include "engine/replication/replication_component_set.h"
#include "engine/replication/replication_id_map.h"
#include "engine/replication/replication_schema.h"
#include "engine/replication/snapshot.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/serialization/reflection_registry.h"

#include <gtest/gtest.h>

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
