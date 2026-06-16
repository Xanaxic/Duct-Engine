#pragma once

#include "engine/core/error/result.h"
#include "engine/ecs/system.h"
#include "engine/networking/loopback_transport.h"
#include "engine/replication/replication_component_set.h"
#include "engine/replication/replication_id_map.h"
#include "engine/replication/replication_schema.h"
#include "engine/scene/scene_world.h"

namespace duct::replication {

/// Thin ECS system that captures authoritative state and sends a snapshot packet.
///
/// Transport/schema/component set/id map are construction-time borrows. The tick
/// is always read from SimulationStep in the World published by SimulationDomain.
/// The D/N2 pilot system shell is Transform-only because scheduler access
/// metadata is compile-time typed; generic schema-driven capture remains in
/// CaptureSnapshot().
class ReplicationCaptureSystem final : public ecs::System {
public:
    ReplicationCaptureSystem(ecs::World& world,
                             const ReplicationSchema& schema,
                             const ReplicationComponentSet& componentSet,
                             const ReplicationIdMap& idMap,
                             networking::LoopbackTransport& transport);

    void OnUpdate() override;
    [[nodiscard]] auto DeclareAccess() const -> ecs::SystemAccess override;
    [[nodiscard]] auto LastError() const -> Result<void> override;

private:
    const ReplicationSchema* schema_ = nullptr;
    const ReplicationComponentSet* componentSet_ = nullptr;
    const ReplicationIdMap* idMap_ = nullptr;
    networking::LoopbackTransport* transport_ = nullptr;
    Result<void> lastError_ = Result<void>::Ok();
};

/// Thin ECS system that polls a snapshot packet and applies it to the client world.
///
/// The transport is not an ECS resource; DeclareAccess only describes ECS state.
/// The D/N2 pilot system shell is Transform-only for the same access-metadata
/// reason as ReplicationCaptureSystem.
class ReplicationApplySystem final : public ecs::System {
public:
    ReplicationApplySystem(ecs::World& world,
                           scene::SceneWorld& sceneWorld,
                           const ReplicationSchema& schema,
                           const ReplicationComponentSet& componentSet,
                           const ReplicationIdMap& idMap,
                           networking::LoopbackTransport& transport);

    void OnUpdate() override;
    [[nodiscard]] auto DeclareAccess() const -> ecs::SystemAccess override;
    [[nodiscard]] auto LastError() const -> Result<void> override;

private:
    scene::SceneWorld* sceneWorld_ = nullptr;
    const ReplicationSchema* schema_ = nullptr;
    const ReplicationComponentSet* componentSet_ = nullptr;
    const ReplicationIdMap* idMap_ = nullptr;
    networking::LoopbackTransport* transport_ = nullptr;
    Result<void> lastError_ = Result<void>::Ok();
};

} // namespace duct::replication
