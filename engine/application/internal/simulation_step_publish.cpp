#include "engine/application/internal/simulation_step_publish.h"

#include "engine/core/time/simulation_step.h"
#include "engine/ecs/world.h"

namespace duct::app {

auto AcquireSimulationStep(ecs::World& world) -> time::SimulationStep& {
    // Get-or-create WITHOUT resetting: a bare SetSingleton<SimulationStep>() would
    // assign a default-constructed value and clobber whatever the loop already
    // published this frame (dt/tick vs alpha have independent lifecycles). Reuse
    // the existing instance when present; only create it on the first frame.
    if (auto existing = world.GetSingleton<time::SimulationStep>(); existing.IsOk()) {
        return existing.Unwrap().get();
    }
    return world.SetSingleton<time::SimulationStep>();
}

} // namespace duct::app
