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
        .Reads<scene::SceneId>()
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
    core::SceneEntityId sourceEntity{};
    RenderEnvironmentData data;
    std::uint32_t activeCount = 0;

    world_.ForEachEntityWith<const duct::scene::EnvironmentComponent>(
        [&](duct::ecs::EntityHandle entity, const duct::scene::EnvironmentComponent& environment) {
            data.hasAuthoredEnvironment = true;
            if (!environment.isActive) {
                return;
            }
            ++activeCount;
            if (selectedEnvironment == nullptr) {
                selectedEnvironment = &environment;
                if (const auto* identity = world_.TryGetComponent<scene::SceneId>(entity))
                    sourceEntity = identity->value;
            }
        });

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
                "is disabled in the editor until only one is active (%u)",
                activeCount);
        }
        world_.SetSingleton<RenderEnvironmentData>(data);
        return;
    }

    ClearLoggedIssue();
    data.hasEnvironment = true;
    data.sourceEntity = sourceEntity;
    data.status = selectedEnvironment->skyMode == scene::SkyMode::Hdri &&
                          selectedEnvironment->environment.IsNull()
                      ? RenderEnvironmentStatus::NullEnvironmentRef
                      : RenderEnvironmentStatus::Valid;
    data.environment = selectedEnvironment->environment;
    data.physicalSky = selectedEnvironment->PhysicalSky();
    data.exposure = selectedEnvironment->Exposure();
    data.exposureIssue = scene::ValidateExposureFields(data.exposure);
    data.ambientOcclusion = selectedEnvironment->AmbientOcclusion();
    data.ambientOcclusionIssue = scene::ValidateAmbientOcclusionFields(data.ambientOcclusion);
    data.bloom = selectedEnvironment->Bloom();
    data.bloomIssue = scene::ValidateBloomFields(data.bloom);
    world_.SetSingleton<RenderEnvironmentData>(data);
}

} // namespace duct::scene_renderer
