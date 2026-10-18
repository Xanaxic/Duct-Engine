#include "render_lighting_system.h"

#include "render_lighting.h"

#include "engine/core/log/log.h"
#include "engine/core/math/epsilon.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/light.h"

namespace duct::scene_renderer {

namespace {

constexpr duct::log::Category kLogCategory{"RenderLightingSystem"};

[[nodiscard]] auto HasNegativeFiniteChannel(duct::math::float3 value) noexcept -> bool {
    return value.x < 0.0F || value.y < 0.0F || value.z < 0.0F;
}

[[nodiscard]] auto ClampNonNegative(duct::math::float3 value) noexcept -> duct::math::float3 {
    return duct::math::Max(value, duct::math::float3{0.0F, 0.0F, 0.0F});
}

} // namespace

RenderLightingSystem::RenderLightingSystem(duct::ecs::World& world) : duct::ecs::System(world) {}

auto RenderLightingSystem::DeclareAccess() const -> duct::ecs::SystemAccess {
    // Reads directional lights and writes the renderer-facing lighting resource.
    return duct::ecs::SystemAccess{}
        .Reads<duct::scene::DirectionalLight>()
        .WritesResource<RenderLightingData>();
}

auto RenderLightingSystem::ShouldLogIssue(LoggedIssue issue, std::uint32_t lightCount) noexcept
    -> bool {
    const bool changed =
        issue != lastLoggedIssue_ || lightCount != lastLoggedDirectionalLightCount_;
    lastLoggedIssue_ = issue;
    lastLoggedDirectionalLightCount_ = lightCount;
    return changed;
}

void RenderLightingSystem::ClearLoggedIssue() noexcept {
    lastLoggedIssue_ = LoggedIssue::None;
    lastLoggedDirectionalLightCount_ = 0;
}

void RenderLightingSystem::OnUpdate() {
    const duct::scene::DirectionalLight* selectedLight = nullptr;
    std::uint32_t lightCount = 0;

    world_.ForEachEntityWith<const duct::scene::DirectionalLight>(
        [&](duct::ecs::EntityHandle, const duct::scene::DirectionalLight& light) {
            ++lightCount;
            if (selectedLight == nullptr) {
                selectedLight = &light;
            }
        });

    RenderLightingData data;
    data.directionalLightCount = lightCount;

    if (lightCount == 0) {
        ClearLoggedIssue();
        world_.SetSingleton<RenderLightingData>(data);
        return;
    }

    if (lightCount > 1) {
        data.status = RenderLightingStatus::MultipleDirectionalLights;
        if (ShouldLogIssue(LoggedIssue::MultipleDirectionalLights, lightCount)) {
            duct::log::Write(duct::log::Level::Warn, kLogCategory,
                             "Multiple DirectionalLight components found; disabling directional "
                             "lighting until the scene has exactly one (%u)",
                             lightCount);
        }
        world_.SetSingleton<RenderLightingData>(data);
        return;
    }

    const auto& light = *selectedLight;
    const auto normalizedDirection = duct::math::TryNormalize(light.directionTowardLight);
    if (normalizedDirection.IsErr()) {
        data.status = RenderLightingStatus::InvalidLightData;
        if (ShouldLogIssue(LoggedIssue::DegenerateDirection, lightCount)) {
            duct::log::Write(duct::log::Level::Warn, kLogCategory,
                             "DirectionalLight has a degenerate or non-finite direction; "
                             "disabling directional lighting until it changes");
        }
        world_.SetSingleton<RenderLightingData>(data);
        return;
    }

    if (!duct::math::IsFinite(light.color) || !duct::math::IsFinite(light.intensity) ||
        !duct::math::IsFinite(light.ambientStrength)) {
        data.status = RenderLightingStatus::InvalidLightData;
        if (ShouldLogIssue(LoggedIssue::NonFiniteData, lightCount)) {
            duct::log::Write(
                duct::log::Level::Warn, kLogCategory,
                "DirectionalLight has non-finite color, intensity, or ambient strength; disabling "
                "directional lighting until it changes");
        }
        world_.SetSingleton<RenderLightingData>(data);
        return;
    }

    bool clampedNegative = false;
    data.color = light.color;
    if (HasNegativeFiniteChannel(data.color)) {
        data.color = ClampNonNegative(data.color);
        clampedNegative = true;
    }

    data.intensity = light.intensity;
    if (data.intensity < 0.0F) {
        data.intensity = 0.0F;
        clampedNegative = true;
    }

    data.ambientStrength = light.ambientStrength;
    if (data.ambientStrength < 0.0F) {
        data.ambientStrength = 0.0F;
        clampedNegative = true;
    }

    data.hasDirectionalLight = true;
    data.castsShadow = light.castsShadow;
    data.shadowDepthBias = light.shadowDepthBias;
    data.shadowNormalOffset = light.shadowNormalOffset;
    data.status =
        clampedNegative ? RenderLightingStatus::InvalidLightData : RenderLightingStatus::Valid;
    data.directionTowardLight = normalizedDirection.Unwrap();

    if (clampedNegative) {
        if (ShouldLogIssue(LoggedIssue::NegativeValuesClamped, lightCount)) {
            duct::log::Write(duct::log::Level::Warn, kLogCategory,
                             "DirectionalLight has negative finite values; clamped them to zero");
        }
    } else {
        ClearLoggedIssue();
    }

    world_.SetSingleton<RenderLightingData>(data);
}

} // namespace duct::scene_renderer
