#pragma once

#include "engine/core/error/result.h"
#include "engine/ecs/scheduler.h"
#include "engine/ecs/scheduler_type_id.h"

#include <cstdint>
#include <memory>

namespace duct::ecs {

class System;
class World;

/// Fixed-step ECS execution domain.
///
/// Publishes the authoritative SimulationStep dt/tick into the World, executes
/// the existing Scheduler, then aggregates recoverable system errors.
class SimulationDomain {
  public:
    explicit SimulationDomain(World& world);
    ~SimulationDomain();

    SimulationDomain(const SimulationDomain&) = delete;
    auto operator=(const SimulationDomain&) -> SimulationDomain& = delete;

    [[nodiscard]] auto RegisterSystem(Stage stage, System& system) -> SystemId;
    [[nodiscard]] auto Build() -> Result<void>;
    [[nodiscard]] auto Step(float fixedDeltaSeconds, std::uint64_t tick) -> Result<void>;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::ecs
