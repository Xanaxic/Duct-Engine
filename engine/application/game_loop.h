#pragma once

#include "engine/core/error/result.h"

namespace duct::ecs {
class World;
} // namespace duct::ecs

namespace duct::time {
struct SimulationStep;
} // namespace duct::time

namespace duct::app {

class Application;

/// Game loop driver. Called from Application::Run().
/// Separated into its own unit for testability and clarity.
namespace game_loop {

/// Execute the main loop until quit is requested.
/// Takes the Application's Impl reference directly.
/// Returns Ok on clean exit, Err on unrecoverable failure.
auto Run(Application& app) -> Result<void>;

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

} // namespace game_loop
} // namespace duct::app
