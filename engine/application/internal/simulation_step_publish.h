#pragma once

// Internal to duct_application. The SimulationStep publish protocol — used by the
// game loop today and by a future SimulationDomain/registrar. Standalone (only
// forward declarations) so consumers and tests do not pull in the engine context
// or render stack that application_internal.h carries.

namespace duct::ecs {
class World;
} // namespace duct::ecs

namespace duct::time {
struct SimulationStep;
} // namespace duct::time

namespace duct::app {

/// Get-or-create the SimulationStep singleton WITHOUT resetting existing fields.
///
/// World::SetSingleton<T>() assigns a *default-constructed* T (its impl is
/// `ctx().insert_or_assign<T>(T{...})`), so publishing the loop's dt/tick and the
/// per-frame interpolationAlpha through two separate SetSingleton calls would zero
/// each other's writes. The three fields have independent lifecycles (tick/dt are
/// written per fixed step; alpha is a render-side blend factor written every frame
/// even when zero fixed steps run), so every publisher routes through this
/// acquire-then-mutate-in-place helper. Re-acquire (rather than holding the
/// reference) across scheduler Execute() so a future system inserting a new
/// singleton type mid-step cannot invalidate it via context rehash.
[[nodiscard]] auto AcquireSimulationStep(ecs::World& world) -> time::SimulationStep&;

} // namespace duct::app
