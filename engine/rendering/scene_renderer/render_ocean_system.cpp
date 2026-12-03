#include "render_ocean_system.h"

#include "engine/core/log/log.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/transform.h"

#include <cmath>

namespace duct::scene_renderer {

namespace {
constexpr log::Category kLogCategory{"RenderOceanSystem"};
}

RenderOceanSystem::RenderOceanSystem(ecs::World& world) : ecs::System(world) {}

auto RenderOceanSystem::DeclareAccess() const -> ecs::SystemAccess {
    return ecs::SystemAccess{}
        .Reads<scene::OceanComponent>()
        .Reads<scene::LocalToWorld>()
        .Reads<scene::SceneId>()
        .WritesResource<RenderOceanData>();
}

void RenderOceanSystem::OnUpdate() {
    RenderOceanData data;
    std::uint32_t count = 0;
    bool invalid = false;
    world_.ForEachEntityWith<const scene::OceanComponent>(
        [&](ecs::EntityHandle entity, const scene::OceanComponent& ocean) {
            if (!ocean.isActive)
                return;
            if (++count != 1)
                return;
            const auto* transform = world_.TryGetComponent<scene::LocalToWorld>(entity);
            const auto issue = scene::ValidateOceanFields(ocean);
            if (issue != scene::OceanFieldIssue::None || !transform ||
                !std::isfinite(transform->matrix.m[3][1])) {
                invalid = true;
                if (!invalid_) {
                    const auto message = issue == scene::OceanFieldIssue::None
                                             ? "Ocean requires a finite world elevation"
                                             : scene::OceanIssueMessage(issue);
                    DUCT_LOG_WARN(kLogCategory, "%.*s", static_cast<int>(message.size()),
                                  message.data());
                }
                return;
            }
            const auto* identity = world_.TryGetComponent<scene::SceneId>(entity);
            data = {.hasOcean = true,
                    .settings = ocean,
                    .seaLevel = transform->matrix.m[3][1],
                    .sourceEntity = identity ? identity->value : core::SceneEntityId{}};
        });
    // Same policy as Environment: ambiguity disables the contribution, rather than
    // basing the winner on ECS storage order.
    if (count > 1) {
        data = {};
        if (activeCount_ != count)
            DUCT_LOG_WARN(kLogCategory, "Only one active Ocean is supported (%u active)", count);
    }
    activeCount_ = count;
    invalid_ = invalid;
    world_.SetSingleton<RenderOceanData>(data);
}

} // namespace duct::scene_renderer
