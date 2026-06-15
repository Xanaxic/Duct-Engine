#include "velocity_integrator.h"

#include "engine/core/log/log.h"
#include "engine/core/time/simulation_step.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/velocity.h"
#include "engine/scene/transform_dirty.h"

namespace duct::scene {

namespace {
constexpr duct::log::Category kLogCategory{"VelocityIntegrator"};
} // namespace

VelocityIntegrator::VelocityIntegrator(duct::ecs::World& world)
    : duct::ecs::System(world) {}

auto VelocityIntegrator::DeclareAccess() const -> duct::ecs::SystemAccess {
    return duct::ecs::SystemAccess{}
        .Reads<Velocity>()
        .Writes<Transform>()
        .Writes<TransformDirty>()
        .ReadsResource<duct::time::SimulationStep>()
        .WritesResource<TransformDirtyQueue>();
}

void VelocityIntegrator::OnUpdate() {
    lastError_ = duct::Result<void>::Ok();

    auto stepResult = world_.GetSingleton<duct::time::SimulationStep>();
    if (stepResult.IsErr()) {
        return; // Not being driven by the simulation domain this run.
    }
    const float dt = stepResult.Unwrap().get().fixedDeltaSeconds;
    if (dt <= 0.0F) {
        return;
    }

    world_.ForEachEntityWith<Transform, const Velocity>(
        [&](duct::ecs::EntityHandle entity, Transform& transform, const Velocity& velocity) {
            const duct::math::float3 delta = velocity.linear * dt;
            if (delta == duct::math::float3{0.0F, 0.0F, 0.0F}) {
                return;
            }
            transform.position += delta;

            // Single dirty-protocol source — never re-implement queueing here.
            if (auto markResult = scene::MarkTransformDirty(world_, entity); markResult.IsErr()) {
                if (lastError_.IsOk()) {
                    lastError_ = duct::Result<void>::Err(markResult.GetError(),
                                                         std::string(markResult.GetMessage()));
                }
                DUCT_LOG_ERROR(kLogCategory,
                               "MarkTransformDirty failed for entity %u: %.*s — render domain "
                               "will not see this displacement",
                               entity.index, static_cast<int>(markResult.GetMessage().size()),
                               markResult.GetMessage().data());
            }
        });
}

} // namespace duct::scene
