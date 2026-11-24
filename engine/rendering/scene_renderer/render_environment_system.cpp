#include "render_environment_system.h"

#include "render_environment.h"

#include "engine/core/log/log.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/environment.h"

namespace duct::scene_renderer {

namespace {

constexpr duct::log::Category kLogCategory{"RenderEnvironmentSystem"};

} // namespace

RenderEnvironmentSystem::RenderEnvironmentSystem(duct::ecs::World& world)
    : duct::ecs::System(world) {}

auto RenderEnvironmentSystem::DeclareAccess() const -> duct::ecs::SystemAccess {
    return duct::ecs::SystemAccess{}
        .Reads<duct::scene::EnvironmentComponent>()
        .WritesResource<RenderEnvironmentData>();
}

auto RenderEnvironmentSystem::ShouldLogIssue(LoggedIssue issue, std::uint32_t activeCount) noexcept
    -> bool {
    const bool changed =
        issue != lastLoggedIssue_ || activeCount != lastLoggedActiveEnvironmentCount_;
    lastLoggedIssue_ = issue;
    lastLoggedActiveEnvironmentCount_ = activeCount;
    return changed;
}

void RenderEnvironmentSystem::ClearLoggedIssue() noexcept {
    lastLoggedIssue_ = LoggedIssue::None;
    lastLoggedActiveEnvironmentCount_ = 0;
}

void RenderEnvironmentSystem::OnUpdate() {
    const duct::scene::EnvironmentComponent* selectedEnvironment = nullptr;
    std::uint32_t activeCount = 0;

    world_.ForEachEntityWith<const duct::scene::EnvironmentComponent>(
        [&](duct::ecs::EntityHandle, const duct::scene::EnvironmentComponent& environment) {
            if (!environment.isActive) {
                return;
            }
            ++activeCount;
            if (selectedEnvironment == nullptr) {
                selectedEnvironment = &environment;
            }
        });

    RenderEnvironmentData data;
    data.activeEnvironmentCount = activeCount;

    if (activeCount == 0) {
        ClearLoggedIssue();
        world_.SetSingleton<RenderEnvironmentData>(data);
        return;
    }

    if (activeCount > 1) {
        data.status = RenderEnvironmentStatus::MultipleActiveEnvironments;
        if (ShouldLogIssue(LoggedIssue::MultipleActiveEnvironments, activeCount)) {
            duct::log::Write(
                duct::log::Level::Warn, kLogCategory,
                "Multiple active EnvironmentComponent instances found; environment lighting "
                "state is invalid until the scene has exactly one (%u)",
                activeCount);
        }
        world_.SetSingleton<RenderEnvironmentData>(data);
        return;
    }

    if (selectedEnvironment == nullptr || selectedEnvironment->environment.IsNull()) {
        data.status = RenderEnvironmentStatus::NullEnvironmentRef;
        if (ShouldLogIssue(LoggedIssue::NullEnvironmentRef, activeCount)) {
            duct::log::Write(duct::log::Level::Warn, kLogCategory,
                             "Active EnvironmentComponent has a null environment reference; "
                             "environment lighting state is invalid until it is assigned");
        }
        world_.SetSingleton<RenderEnvironmentData>(data);
        return;
    }

    ClearLoggedIssue();
    data.hasEnvironment = true;
    data.status = RenderEnvironmentStatus::Valid;
    data.environment = selectedEnvironment->environment;
    data.exposure = selectedEnvironment->Exposure();
    data.exposureIssue = scene::ValidateExposureFields(data.exposure);
    data.ambientOcclusion = selectedEnvironment->AmbientOcclusion();
    data.ambientOcclusionIssue = scene::ValidateAmbientOcclusionFields(data.ambientOcclusion);
    data.bloom = selectedEnvironment->Bloom();
    data.bloomIssue = scene::ValidateBloomFields(data.bloom);
    data.antiAliasing = selectedEnvironment->AntiAliasing();
    data.antiAliasingIssue = scene::ValidateAntiAliasingFields(data.antiAliasing);
    world_.SetSingleton<RenderEnvironmentData>(data);
}

} // namespace duct::scene_renderer
