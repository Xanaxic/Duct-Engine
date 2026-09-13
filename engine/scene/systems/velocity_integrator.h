#pragma once

#include "engine/core/error/result.h"
#include "engine/ecs/system.h"

namespace duct::scene {

/// Fixed-timestep kinematic integrator. Advances Transform.position by
/// Velocity.linear * SimulationStep.fixedDeltaSeconds and re-marks moved
/// entities dirty (via scene::MarkTransformDirty — the single dirty-protocol
/// source) so the render domain's ComputeWorldTransforms re-flushes
/// LocalToWorld. The minimal real simulation system proving the simulation
/// execution domain.
class VelocityIntegrator final : public duct::ecs::System {
  public:
    explicit VelocityIntegrator(duct::ecs::World& world);
    void OnUpdate() override;
    [[nodiscard]] auto DeclareAccess() const -> duct::ecs::SystemAccess override;

    /// First dirty-marking error from the most recent OnUpdate (Ok if none).
    [[nodiscard]] auto LastError() const -> Result<void> override { return lastError_; }

  private:
    Result<void> lastError_ = Result<void>::Ok();
};

} // namespace duct::scene
