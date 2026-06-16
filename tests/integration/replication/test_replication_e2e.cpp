#include "engine/ecs/simulation_domain.h"
#include "engine/networking/loopback_transport.h"
#include "engine/replication/announce.h"
#include "engine/replication/replication_component_set.h"
#include "engine/replication/replication_id_map.h"
#include "engine/replication/replication_schema.h"
#include "engine/replication/replication_system.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/serialization/reflection_registry.h"

#include <gtest/gtest.h>

#include <string>

using duct::core::SceneEntityId;
using duct::core::TypeRegistry;
using duct::ecs::SimulationDomain;
using duct::ecs::Stage;
using duct::ecs::World;
using duct::math::float3;
using duct::math::Quat;
using duct::networking::ChannelId;
using duct::networking::ConnectionId;
using duct::networking::LoopbackTransport;
using duct::networking::NetworkEntityId;
using duct::replication::AnnounceEntry;
using duct::replication::ReplicationApplySystem;
using duct::replication::ReplicationCaptureSystem;
using duct::replication::ReplicationComponentSet;
using duct::replication::ReplicationIdMap;
using duct::scene::ComputeWorldTransforms;
using duct::scene::LocalToWorld;
using duct::scene::SceneWorld;
using duct::scene::Transform;
using duct::serial::ReflectionRegistry;

namespace {

struct ReplicationE2EFixture {
    TypeRegistry typeRegistry;
    ReflectionRegistry reflection{typeRegistry};
    ReplicationComponentSet componentSet;
    duct::replication::ReplicationSchema schema;

    ReplicationE2EFixture() {
        EXPECT_TRUE(Transform::RegisterReflection(reflection).IsOk());
        EXPECT_TRUE(componentSet.RegisterReplicatedComponent<Transform>().IsOk());
        auto schemaResult = duct::replication::BuildReplicationSchema(typeRegistry, componentSet);
        EXPECT_TRUE(schemaResult.IsOk()) << schemaResult.GetMessage();
        schema = schemaResult.Unwrap();
    }
};

auto ApplyAnnounceThroughTransport(LoopbackTransport& transport, SceneWorld& clientScene,
                                   ReplicationIdMap& clientIds, NetworkEntityId networkId,
                                   SceneEntityId sceneId) -> duct::Result<void> {
    const AnnounceEntry entry{.networkId = networkId, .sceneId = sceneId};
    auto bytes = duct::replication::EncodeAnnounce({&entry, 1});
    if (bytes.IsErr()) {
        return duct::Result<void>::Err(bytes.GetError(), std::string(bytes.GetMessage()));
    }

    auto sendResult = transport.Send(ConnectionId{1}, ChannelId{0}, bytes.Unwrap());
    if (sendResult.IsErr()) {
        return sendResult;
    }

    auto packet = transport.Poll();
    if (packet.IsErr()) {
        return duct::Result<void>::Err(packet.GetError(), std::string(packet.GetMessage()));
    }
    if (!packet.Unwrap().has_value()) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                      "announce packet was not queued");
    }

    return duct::replication::ApplyAnnounce(packet.Unwrap()->bytes, clientScene, clientIds);
}

} // namespace

TEST(ReplicationE2E, DomainStepsCarryTransformSnapshotAfterAnnounce) {
    ReplicationE2EFixture fixture;

    World hostWorld;
    SceneWorld hostScene(hostWorld);
    World clientWorld;
    SceneWorld clientScene(clientWorld);

    const SceneEntityId sceneId{0xA001ULL, 0xB002ULL};
    auto hostEntity = hostScene.CreateEntityWithId(sceneId);
    auto clientEntity = clientScene.CreateEntityWithId(sceneId);
    ASSERT_TRUE(hostEntity.IsOk()) << hostEntity.GetMessage();
    ASSERT_TRUE(clientEntity.IsOk()) << clientEntity.GetMessage();

    auto& hostTransform = hostWorld.GetComponent<Transform>(hostEntity.Unwrap()).Unwrap().get();
    hostTransform.position = float3{12.0F, 13.0F, 14.0F};
    hostTransform.rotation = Quat{0.0F, 0.1F, 0.2F, 0.97F};
    hostTransform.scale = float3{9.0F, 9.0F, 9.0F};

    auto& clientTransform = clientWorld.GetComponent<Transform>(clientEntity.Unwrap()).Unwrap().get();
    clientTransform.position = float3{-1.0F, -1.0F, -1.0F};
    clientTransform.scale = float3{2.0F, 3.0F, 4.0F};

    ReplicationIdMap hostIds;
    ReplicationIdMap clientIds;
    const NetworkEntityId networkId{7};
    ASSERT_TRUE(hostIds.Insert(networkId, hostEntity.Unwrap()).IsOk());

    LoopbackTransport transport;
    ASSERT_TRUE(ApplyAnnounceThroughTransport(transport, clientScene, clientIds, networkId, sceneId)
                    .IsOk());

    ReplicationCaptureSystem capture(hostWorld, fixture.schema, fixture.componentSet, hostIds,
                                     transport);
    ReplicationApplySystem apply(clientWorld, clientScene, fixture.schema, fixture.componentSet,
                                 clientIds, transport);
    SimulationDomain hostDomain(hostWorld);
    SimulationDomain clientDomain(clientWorld);
    const auto hostSystemId = hostDomain.RegisterSystem(Stage::Update, capture);
    const auto clientSystemId = clientDomain.RegisterSystem(Stage::Update, apply);
    (void)hostSystemId;
    (void)clientSystemId;
    ASSERT_TRUE(hostDomain.Build().IsOk());
    ASSERT_TRUE(clientDomain.Build().IsOk());

    ASSERT_TRUE(hostDomain.Step(1.0F / 60.0F, 42).IsOk());
    ASSERT_TRUE(clientDomain.Step(1.0F / 60.0F, 42).IsOk());

    const auto& applied = clientWorld.GetComponent<Transform>(clientEntity.Unwrap()).Unwrap().get();
    EXPECT_FLOAT_EQ(applied.position.x, 12.0F);
    EXPECT_FLOAT_EQ(applied.position.y, 13.0F);
    EXPECT_FLOAT_EQ(applied.position.z, 14.0F);
    EXPECT_FLOAT_EQ(applied.rotation.y, 0.1F);
    EXPECT_FLOAT_EQ(applied.rotation.w, 0.97F);
    EXPECT_FLOAT_EQ(applied.scale.x, 2.0F);
    EXPECT_FLOAT_EQ(applied.scale.y, 3.0F);

    ComputeWorldTransforms compute(clientWorld);
    compute.OnUpdate();
    const auto& ltw = clientWorld.GetComponent<LocalToWorld>(clientEntity.Unwrap()).Unwrap().get();
    EXPECT_FLOAT_EQ(ltw.matrix.GetTranslation().x, 12.0F);
}

TEST(ReplicationE2E, SnapshotWithoutAnnounceFailsThroughDomainStep) {
    ReplicationE2EFixture fixture;

    World hostWorld;
    SceneWorld hostScene(hostWorld);
    World clientWorld;
    SceneWorld clientScene(clientWorld);

    const SceneEntityId sceneId{0xC001ULL, 0xD002ULL};
    auto hostEntity = hostScene.CreateEntityWithId(sceneId);
    ASSERT_TRUE(hostEntity.IsOk()) << hostEntity.GetMessage();

    ReplicationIdMap hostIds;
    ReplicationIdMap clientIds;
    ASSERT_TRUE(hostIds.Insert(NetworkEntityId{11}, hostEntity.Unwrap()).IsOk());

    LoopbackTransport transport;
    ReplicationCaptureSystem capture(hostWorld, fixture.schema, fixture.componentSet, hostIds,
                                     transport);
    ReplicationApplySystem apply(clientWorld, clientScene, fixture.schema, fixture.componentSet,
                                 clientIds, transport);
    SimulationDomain hostDomain(hostWorld);
    SimulationDomain clientDomain(clientWorld);
    const auto hostSystemId = hostDomain.RegisterSystem(Stage::Update, capture);
    const auto clientSystemId = clientDomain.RegisterSystem(Stage::Update, apply);
    (void)hostSystemId;
    (void)clientSystemId;
    ASSERT_TRUE(hostDomain.Build().IsOk());
    ASSERT_TRUE(clientDomain.Build().IsOk());

    ASSERT_TRUE(hostDomain.Step(1.0F / 60.0F, 5).IsOk());
    auto applyResult = clientDomain.Step(1.0F / 60.0F, 5);
    ASSERT_TRUE(applyResult.IsErr());
    EXPECT_EQ(applyResult.GetError(), duct::ErrorCode::EntityNotFound);
}
