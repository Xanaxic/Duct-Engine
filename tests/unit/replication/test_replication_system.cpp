#include "engine/core/time/simulation_step.h"
#include "engine/ecs/scheduler_type_id.h"
#include "engine/networking/loopback_transport.h"
#include "engine/replication/announce.h"
#include "engine/replication/replication_component_set.h"
#include "engine/replication/replication_id_map.h"
#include "engine/replication/replication_schema.h"
#include "engine/replication/replication_system.h"
#include "engine/replication/snapshot.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/serialization/reflection_registry.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <utility>
#include <vector>

using duct::core::SceneEntityId;
using duct::core::TypeRegistry;
using duct::ecs::ResourceTypeIdOf;
using duct::ecs::World;
using duct::networking::NetworkEntityId;
using duct::networking::NetworkTick;
using duct::networking::LoopbackTransport;
using duct::replication::ReplicationApplySystem;
using duct::replication::ReplicationCaptureSystem;
using duct::replication::ReplicationComponentSet;
using duct::replication::ReplicationIdMap;
using duct::replication::ReplicatedComponentSchema;
using duct::replication::ReplicationSchema;
using duct::scene::SceneWorld;
using duct::scene::Transform;
using duct::serial::ReflectionRegistry;

namespace {

struct SystemFixture {
    TypeRegistry typeRegistry;
    ReflectionRegistry reflection{typeRegistry};
    ReplicationComponentSet componentSet;
    duct::replication::ReplicationSchema schema;

    SystemFixture() {
        EXPECT_TRUE(Transform::RegisterReflection(reflection).IsOk());
        EXPECT_TRUE(componentSet.RegisterReplicatedComponent<Transform>().IsOk());
        auto result = duct::replication::BuildReplicationSchema(typeRegistry, componentSet);
        EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
        schema = result.Unwrap();
    }
};

template <typename T>
auto ContainsId(const std::vector<T>& values, T value) -> bool {
    return std::find(values.begin(), values.end(), value) != values.end();
}

auto MakeUnsupportedSchema() -> ReplicationSchema {
    std::vector<ReplicatedComponentSchema> components;
    components.push_back(ReplicatedComponentSchema{
        .typeHash = 0xDEADBEEFULL,
        .typeName = "OtherComponent",
        .schemaHash = 1,
        .properties = {},
    });
    return ReplicationSchema{std::move(components)};
}

} // namespace

TEST(ReplicationSystem, DeclareAccessDescribesEcsStateOnly) {
    SystemFixture fixture;
    World world;
    SceneWorld sceneWorld(world);
    ReplicationIdMap ids;
    LoopbackTransport transport;

    ReplicationCaptureSystem capture(world, fixture.schema, fixture.componentSet, ids, transport);
    auto captureAccess = capture.DeclareAccess();
    EXPECT_TRUE(ContainsId(captureAccess.reads, duct::ecs::ComponentTypeIdOf<Transform>()));
    EXPECT_TRUE(ContainsId(captureAccess.readsResource,
                           ResourceTypeIdOf<duct::time::SimulationStep>()));
    EXPECT_TRUE(captureAccess.requiresSyncPoint);
    EXPECT_TRUE(captureAccess.mainThreadOnly);

    ReplicationApplySystem apply(world, fixture.schema, fixture.componentSet, ids, transport);
    auto applyAccess = apply.DeclareAccess();
    EXPECT_TRUE(ContainsId(applyAccess.writes, duct::ecs::ComponentTypeIdOf<Transform>()));
    EXPECT_FALSE(ContainsId(applyAccess.readsResource,
                            ResourceTypeIdOf<duct::time::SimulationStep>()));
    EXPECT_TRUE(ContainsId(applyAccess.writesResource,
                           ResourceTypeIdOf<duct::scene::TransformDirtyQueue>()));
    EXPECT_TRUE(applyAccess.requiresSyncPoint);
    EXPECT_TRUE(applyAccess.mainThreadOnly);
}

TEST(ReplicationSystem, CaptureRequiresSimulationStepSingleton) {
    SystemFixture fixture;
    World world;
    ReplicationIdMap ids;
    LoopbackTransport transport;
    ReplicationCaptureSystem capture(world, fixture.schema, fixture.componentSet, ids, transport);

    capture.OnUpdate();
    EXPECT_TRUE(capture.LastError().IsErr());
}

TEST(ReplicationSystem, CaptureReadsTickFromSimulationStep) {
    SystemFixture fixture;
    World world;
    SceneWorld sceneWorld(world);
    auto entity = sceneWorld.CreateEntityWithId(SceneEntityId{1, 2});
    ASSERT_TRUE(entity.IsOk()) << entity.GetError().Message();
    ReplicationIdMap ids;
    ASSERT_TRUE(ids.Insert(NetworkEntityId{1}, entity.Unwrap()).IsOk());
    auto& step = world.SetSingleton<duct::time::SimulationStep>();
    step.tick = 88;
    step.fixedDeltaSeconds = 1.0F / 60.0F;

    LoopbackTransport transport;
    ReplicationCaptureSystem capture(world, fixture.schema, fixture.componentSet, ids, transport);
    capture.OnUpdate();
    ASSERT_TRUE(capture.LastError().IsOk()) << capture.LastError().GetError().Message();
    auto packet = transport.Poll();
    ASSERT_TRUE(packet.IsOk()) << packet.GetError().Message();
    ASSERT_TRUE(packet.Unwrap().has_value());
    auto snapshot = duct::replication::DecodeSnapshot(packet.Unwrap()->bytes);
    ASSERT_TRUE(snapshot.IsOk()) << snapshot.GetError().Message();
    EXPECT_EQ(snapshot.Unwrap().tick, NetworkTick{88});
}

TEST(ReplicationSystem, ApplyEmptyQueueIsOk) {
    SystemFixture fixture;
    World world;
    SceneWorld sceneWorld(world);
    ReplicationIdMap ids;
    LoopbackTransport transport;
    ReplicationApplySystem apply(world, fixture.schema, fixture.componentSet, ids, transport);

    apply.OnUpdate();
    EXPECT_TRUE(apply.LastError().IsOk());
}

TEST(ReplicationSystem, CaptureSystemRejectsNonTransformSchemaBeforeEcsAccess) {
    World world;
    auto& step = world.SetSingleton<duct::time::SimulationStep>();
    step.tick = 1;

    auto unsupportedSchema = MakeUnsupportedSchema();
    ReplicationComponentSet componentSet;
    ReplicationIdMap ids;
    LoopbackTransport transport;
    ReplicationCaptureSystem capture(world, unsupportedSchema, componentSet, ids, transport);

    capture.OnUpdate();
    ASSERT_TRUE(capture.LastError().IsErr());
    EXPECT_EQ(capture.LastError().GetError().Code(), duct::ErrorCode::InvalidData);
    auto packet = transport.Poll();
    ASSERT_TRUE(packet.IsOk()) << packet.GetError().Message();
    EXPECT_FALSE(packet.Unwrap().has_value());
}

TEST(ReplicationSystem, ApplySystemRejectsNonTransformSchemaBeforePollingTransport) {
    World world;
    SceneWorld sceneWorld(world);
    auto unsupportedSchema = MakeUnsupportedSchema();
    ReplicationComponentSet componentSet;
    ReplicationIdMap ids;
    LoopbackTransport transport;
    ReplicationApplySystem apply(world, unsupportedSchema, componentSet, ids, transport);

    apply.OnUpdate();
    ASSERT_TRUE(apply.LastError().IsErr());
    EXPECT_EQ(apply.LastError().GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ReplicationSystem, CaptureSystemRejectsEmptySchemaBeforeEcsAccess) {
    World world;
    auto& step = world.SetSingleton<duct::time::SimulationStep>();
    step.tick = 1;

    ReplicationSchema emptySchema;
    ReplicationComponentSet componentSet;
    ReplicationIdMap ids;
    LoopbackTransport transport;
    ReplicationCaptureSystem capture(world, emptySchema, componentSet, ids, transport);

    capture.OnUpdate();
    ASSERT_TRUE(capture.LastError().IsErr());
    EXPECT_EQ(capture.LastError().GetError().Code(), duct::ErrorCode::InvalidData);
    auto packet = transport.Poll();
    ASSERT_TRUE(packet.IsOk()) << packet.GetError().Message();
    EXPECT_FALSE(packet.Unwrap().has_value());
}

TEST(ReplicationSystem, ApplySystemRejectsEmptySchemaBeforePollingTransport) {
    World world;
    SceneWorld sceneWorld(world);
    ReplicationSchema emptySchema;
    ReplicationComponentSet componentSet;
    ReplicationIdMap ids;
    LoopbackTransport transport;
    ReplicationApplySystem apply(world, emptySchema, componentSet, ids, transport);

    apply.OnUpdate();
    ASSERT_TRUE(apply.LastError().IsErr());
    EXPECT_EQ(apply.LastError().GetError().Code(), duct::ErrorCode::InvalidData);
}
