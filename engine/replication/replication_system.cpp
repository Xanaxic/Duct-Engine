#include "engine/replication/replication_system.h"

#include "engine/core/time/simulation_step.h"
#include "engine/replication/apply.h"
#include "engine/replication/capture.h"
#include "engine/replication/snapshot.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/transform.h"

#include <string>

namespace duct::replication {

namespace {
constexpr networking::ConnectionId kLoopbackPeer{1};
constexpr networking::ChannelId kReplicationChannel{0};

[[nodiscard]] auto ValidateTransformOnlySystemSchema(const ReplicationSchema& schema)
    -> Result<void> {
    if (schema.Components().empty()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Replication system shell requires at least one replicated component schema");
    }
    for (const auto& component : schema.Components()) {
        if (component.typeHash != scene::Transform::StaticTypeHash()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Replication system shell only supports Transform schema in the N2 pilot");
        }
    }
    return Result<void>::Ok();
}
} // namespace

ReplicationCaptureSystem::ReplicationCaptureSystem(ecs::World& world,
                                                   const ReplicationSchema& schema,
                                                   const ReplicationComponentSet& componentSet,
                                                   const ReplicationIdMap& idMap,
                                                   networking::LoopbackTransport& transport)
    : ecs::System(world),
      schema_(&schema),
      componentSet_(&componentSet),
      idMap_(&idMap),
      transport_(&transport) {}

void ReplicationCaptureSystem::OnUpdate() {
    lastError_ = Result<void>::Ok();

    auto schemaValidation = ValidateTransformOnlySystemSchema(*schema_);
    if (schemaValidation.IsErr()) {
        lastError_ = Result<void>::Err(schemaValidation.GetError(),
                                       std::string(schemaValidation.GetMessage()));
        return;
    }

    auto stepResult = world_.GetSingleton<time::SimulationStep>();
    if (stepResult.IsErr()) {
        lastError_ = Result<void>::Err(stepResult.GetError(),
                                       std::string(stepResult.GetMessage()));
        return;
    }

    const auto tick = networking::NetworkTick{stepResult.Unwrap().get().tick};
    auto snapshotResult = CaptureSnapshot(world_, *schema_, *componentSet_, *idMap_, tick);
    if (snapshotResult.IsErr()) {
        lastError_ = Result<void>::Err(snapshotResult.GetError(),
                                       std::string(snapshotResult.GetMessage()));
        return;
    }
    auto bytesResult = EncodeSnapshot(snapshotResult.Unwrap());
    if (bytesResult.IsErr()) {
        lastError_ = Result<void>::Err(bytesResult.GetError(),
                                       std::string(bytesResult.GetMessage()));
        return;
    }
    auto bytes = bytesResult.Unwrap();
    auto sendResult = transport_->Send(kLoopbackPeer, kReplicationChannel, bytes);
    if (sendResult.IsErr()) {
        lastError_ = Result<void>::Err(sendResult.GetError(),
                                       std::string(sendResult.GetMessage()));
    }
}

auto ReplicationCaptureSystem::DeclareAccess() const -> ecs::SystemAccess {
    auto access = ecs::SystemAccess{}
                      .Reads<scene::Transform>()
                      .ReadsResource<time::SimulationStep>();
    access.requiresSyncPoint = true;
    access.mainThreadOnly = true;
    return access;
}

auto ReplicationCaptureSystem::LastError() const -> Result<void> {
    return lastError_;
}

ReplicationApplySystem::ReplicationApplySystem(ecs::World& world,
                                               const ReplicationSchema& schema,
                                               const ReplicationComponentSet& componentSet,
                                               const ReplicationIdMap& idMap,
                                               networking::LoopbackTransport& transport)
    : ecs::System(world),
      schema_(&schema),
      componentSet_(&componentSet),
      idMap_(&idMap),
      transport_(&transport) {}

void ReplicationApplySystem::OnUpdate() {
    lastError_ = Result<void>::Ok();

    auto schemaValidation = ValidateTransformOnlySystemSchema(*schema_);
    if (schemaValidation.IsErr()) {
        lastError_ = Result<void>::Err(schemaValidation.GetError(),
                                       std::string(schemaValidation.GetMessage()));
        return;
    }

    auto packetResult = transport_->Poll();
    if (packetResult.IsErr()) {
        lastError_ = Result<void>::Err(packetResult.GetError(),
                                       std::string(packetResult.GetMessage()));
        return;
    }
    auto packet = packetResult.Unwrap();
    if (!packet.has_value()) {
        return;
    }

    auto applyResult = ApplySnapshot(packet->bytes, world_, *schema_, *componentSet_, *idMap_);
    if (applyResult.IsErr()) {
        lastError_ = Result<void>::Err(applyResult.GetError(),
                                       std::string(applyResult.GetMessage()));
    }
}

auto ReplicationApplySystem::DeclareAccess() const -> ecs::SystemAccess {
    auto access = ecs::SystemAccess{}
                      .Writes<scene::Transform>()
                      .Writes<scene::TransformDirty>()
                      .WritesResource<scene::TransformDirtyQueue>();
    access.requiresSyncPoint = true;
    access.mainThreadOnly = true;
    return access;
}

auto ReplicationApplySystem::LastError() const -> Result<void> {
    return lastError_;
}

} // namespace duct::replication
