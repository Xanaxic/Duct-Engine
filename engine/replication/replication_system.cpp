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

[[nodiscard]] auto ValidateTransformOnlySystemSchema(const Schema& schema) -> Result<void> {
    if (schema.Components().empty()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Replication system shell requires at least one replicated component schema",
            duct::ErrorSubsystem::Networking);
    }
    for (const auto& component : schema.Components()) {
        if (component.typeHash != scene::Transform::StaticTypeHash()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Replication system shell only supports Transform schema in the N2 pilot",
                duct::ErrorSubsystem::Networking);
        }
    }
    return Result<void>::Ok();
}
} // namespace

CaptureSystem::CaptureSystem(ecs::World& world, const Schema& schema,
                             const ComponentSet& componentSet, const IdMap& idMap,
                             networking::LoopbackTransport& transport)
    : ecs::System(world), schema_(&schema), componentSet_(&componentSet), idMap_(&idMap),
      transport_(&transport) {}

void CaptureSystem::OnUpdate() {
    lastError_ = CaptureOnce();
}

auto CaptureSystem::CaptureOnce() -> Result<void> {
    auto schemaValidation = ValidateTransformOnlySystemSchema(*schema_);
    if (schemaValidation.IsErr()) {
        return schemaValidation;
    }

    auto stepResult = world_.GetSingleton<time::SimulationStep>();
    if (stepResult.IsErr()) {
        return Result<void>::Err(std::move(stepResult).TakeError());
    }

    const auto tick = networking::NetworkTick{stepResult.Unwrap().get().tick};
    auto snapshotResult = CaptureSnapshot(world_, *schema_, *componentSet_, *idMap_, tick);
    if (snapshotResult.IsErr()) {
        return Result<void>::Err(std::move(snapshotResult).TakeError());
    }
    auto bytesResult = EncodeSnapshot(snapshotResult.Unwrap());
    if (bytesResult.IsErr()) {
        return Result<void>::Err(std::move(bytesResult).TakeError());
    }
    return transport_->Send(kLoopbackPeer, kReplicationChannel, bytesResult.Unwrap());
}

auto CaptureSystem::DeclareAccess() const -> ecs::SystemAccess {
    auto access =
        ecs::SystemAccess{}.Reads<scene::Transform>().ReadsResource<time::SimulationStep>();
    access.requiresSyncPoint = true;
    access.mainThreadOnly = true;
    return access;
}

auto CaptureSystem::LastError() const -> Result<void> {
    return lastError_;
}

ApplySystem::ApplySystem(ecs::World& world, const Schema& schema, const ComponentSet& componentSet,
                         const IdMap& idMap, networking::LoopbackTransport& transport)
    : ecs::System(world), schema_(&schema), componentSet_(&componentSet), idMap_(&idMap),
      transport_(&transport) {}

void ApplySystem::OnUpdate() {
    lastError_ = ApplyOnce();
}

auto ApplySystem::ApplyOnce() -> Result<void> {
    auto schemaValidation = ValidateTransformOnlySystemSchema(*schema_);
    if (schemaValidation.IsErr()) {
        return schemaValidation;
    }

    auto packetResult = transport_->Poll();
    if (packetResult.IsErr()) {
        return Result<void>::Err(std::move(packetResult).TakeError());
    }
    auto packet = packetResult.Unwrap();
    if (!packet.has_value()) {
        return Result<void>::Ok();
    }

    return ApplySnapshot(packet->bytes, world_, *schema_, *componentSet_, *idMap_);
}

auto ApplySystem::DeclareAccess() const -> ecs::SystemAccess {
    auto access = ecs::SystemAccess{}
                      .Writes<scene::Transform>()
                      .Writes<scene::TransformDirty>()
                      .WritesResource<scene::TransformDirtyQueue>();
    access.requiresSyncPoint = true;
    access.mainThreadOnly = true;
    return access;
}

auto ApplySystem::LastError() const -> Result<void> {
    return lastError_;
}

} // namespace duct::replication
