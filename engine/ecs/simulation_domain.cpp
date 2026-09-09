#include "engine/ecs/simulation_domain.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/time/simulation_step.h"
#include "engine/ecs/system.h"
#include "engine/ecs/world.h"

#include <string>
#include <vector>

namespace duct::ecs {

struct SimulationDomain::Impl {
    explicit Impl(World& domainWorld) : world(domainWorld), scheduler(domainWorld) {}

    World& world;
    Scheduler scheduler;
    std::vector<System*> systems;
};

SimulationDomain::SimulationDomain(World& world) : impl_(std::make_unique<Impl>(world)) {}

SimulationDomain::~SimulationDomain() = default;

auto SimulationDomain::RegisterSystem(Stage stage, System& system) -> SystemId {
    const SystemId id = impl_->scheduler.RegisterSystem(stage, system);
    impl_->systems.push_back(&system);
    return id;
}

auto SimulationDomain::Build() -> Result<void> {
    return impl_->scheduler.Build();
}

auto SimulationDomain::Step(float fixedDeltaSeconds, std::uint64_t tick) -> Result<void> {
    auto& step = impl_->world.GetOrCreateSingleton<time::SimulationStep>();
    step.fixedDeltaSeconds = fixedDeltaSeconds;
    step.tick = tick;

    DUCT_TRY(impl_->scheduler.Execute());

    for (const System* system : impl_->systems) {
        DUCT_TRY(system->LastError());
    }
    return Result<void>::Ok();
}

} // namespace duct::ecs
