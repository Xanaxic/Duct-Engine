#include "engine/ecs/simulation_domain.h"

#include "engine/core/time/simulation_step.h"
#include "engine/ecs/system.h"
#include "engine/ecs/world.h"

namespace duct::ecs {

struct SimulationDomain::Impl {
    explicit Impl(World& domainWorld) : world(domainWorld), scheduler(domainWorld) {}

    World& world;
    Scheduler scheduler;
};

SimulationDomain::SimulationDomain(World& world) : impl_(std::make_unique<Impl>(world)) {}

SimulationDomain::~SimulationDomain() = default;

auto SimulationDomain::RegisterSystem(Stage stage, System& system) -> SystemId {
    return impl_->scheduler.RegisterSystem(stage, system);
}

auto SimulationDomain::Build() -> Result<void> {
    return impl_->scheduler.Build();
}

auto SimulationDomain::Step(float fixedDeltaSeconds, std::uint64_t tick) -> Result<void> {
    auto& step = impl_->world.GetOrCreateSingleton<time::SimulationStep>();
    step.fixedDeltaSeconds = fixedDeltaSeconds;
    step.tick = tick;

    return impl_->scheduler.Execute();
}

} // namespace duct::ecs
