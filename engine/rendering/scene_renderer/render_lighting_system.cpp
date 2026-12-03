#include "render_lighting_system.h"

#include "render_lighting.h"

#include "engine/core/log/log.h"
#include "engine/core/math/epsilon.h"
#include "engine/core/math/packing.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/components/transform.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <tuple>
#include <type_traits>
#include <utility>

namespace duct::scene_renderer {

namespace {

constexpr duct::log::Category kLogCategory{"RenderLightingSystem"};

[[nodiscard]] auto HasNegativeFiniteChannel(duct::math::float3 value) noexcept -> bool {
    return value.x < 0.0F || value.y < 0.0F || value.z < 0.0F;
}

[[nodiscard]] auto ClampNonNegative(duct::math::float3 value) noexcept -> duct::math::float3 {
    return duct::math::Max(value, duct::math::float3{0.0F, 0.0F, 0.0F});
}

[[nodiscard]] auto FieldIssueText(scene::LocalLightFieldIssue issue) noexcept -> const char* {
    switch (issue) {
    case scene::LocalLightFieldIssue::None:
        return nullptr;
    case scene::LocalLightFieldIssue::Color:
        return "invalid color";
    case scene::LocalLightFieldIssue::Intensity:
        return "invalid intensity";
    case scene::LocalLightFieldIssue::Range:
        return "invalid range";
    case scene::LocalLightFieldIssue::Angles:
        return "invalid half angles";
    case scene::LocalLightFieldIssue::Dimensions:
        return "invalid rectangle dimensions";
    }
    return nullptr;
}

} // namespace

auto PackLocalLight(const RenderLocalLight& light, math::float3 position) noexcept
    -> std::array<std::uint32_t, 16> {
    const auto bits = [](float value) { return std::bit_cast<std::uint32_t>(value); };
    const auto scattering = scene::IsVolumetricScatteringValid(light.volumetricScattering)
                                ? light.volumetricScattering
                                : 0.0F;
    const std::uint32_t half = math::FloatToHalfBits(scattering) ^ 0x3c00U;
    const auto kind = (static_cast<std::uint32_t>(light.kind) & 3U) | (half << 2U) |
                      (light.baked ? 0x80000000U : 0U);
    if (light.kind == LocalLightKind::Rectangle) {
        const auto& q = light.rotation;
        const auto radius = light.range + std::hypot(light.width * .5F, light.height * .5F);
        return {bits(position.x),    bits(position.y),
                bits(position.z),    bits(radius),
                bits(q.x),           bits(q.y),
                bits(q.z),           bits(q.w),
                bits(light.color.x), bits(light.color.y),
                bits(light.color.z), bits(light.intensity),
                bits(light.width),   kind,
                bits(light.height),  bits(light.range)};
    }
    return {bits(position.x),
            bits(position.y),
            bits(position.z),
            bits(light.range),
            bits(light.axis.x),
            bits(light.axis.y),
            bits(light.axis.z),
            bits(light.cosOuter),
            bits(light.color.x),
            bits(light.color.y),
            bits(light.color.z),
            bits(light.intensity),
            bits(light.cosInner),
            kind,
            0,
            0};
}

RenderLightingSystem::RenderLightingSystem(duct::ecs::World& world) : duct::ecs::System(world) {}

auto RenderLightingSystem::DeclareAccess() const -> duct::ecs::SystemAccess {
    return duct::ecs::SystemAccess{}
        .Reads<duct::scene::DirectionalLight>()
        .Reads<scene::PointLight>()
        .Reads<scene::SpotLight>()
        .Reads<scene::RectangleLight>()
        .Reads<scene::SceneId>()
        .Reads<duct::scene::LocalToWorld>()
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

void RenderLightingSystem::CollectLocalLights(RenderLightingData& data) {
    std::vector<RenderLocalLight> lights;
    decltype(lastLocalLightIssues_) issues;
    const auto collect = [&]<typename Light>(const Light& light, const scene::SceneId& identity,
                                             const scene::LocalToWorld& world) {
        if (identity.value.IsNull())
            return;
        constexpr bool isSpot = std::is_same_v<Light, scene::SpotLight>;
        constexpr bool isRectangle = std::is_same_v<Light, scene::RectangleLight>;
        constexpr auto kind = isRectangle ? LocalLightKind::Rectangle
                              : isSpot    ? LocalLightKind::Spot
                                          : LocalLightKind::Point;
        constexpr auto slot = static_cast<std::size_t>(kind);
        RenderLocalLight record{.id = identity.value,
                                .position = world.matrix.GetTranslation(),
                                .color = light.color,
                                .range = light.range,
                                .kind = kind,
                                .enabled = light.enabled,
                                .baked = light.baked};
        record.volumetricScattering = light.volumetricScattering;
        if constexpr (isRectangle) {
            record.intensity = light.luminance;
            record.width = light.width;
            record.height = light.height;
        } else {
            record.intensity = light.intensity;
        }
        const char* issue = FieldIssueText(scene::ValidateLocalLightFields(light));
        if (!issue && !math::IsFinite(record.position))
            issue = "invalid world position";
        if constexpr (isSpot || isRectangle) {
            if (!issue) {
                const auto& q = world.rotation;
                const auto lengthSquared = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
                if (!math::IsFinite(lengthSquared) ||
                    lengthSquared <= math::kEpsilon * math::kEpsilon) {
                    issue = "invalid world rotation";
                } else if constexpr (isRectangle) {
                    record.rotation = q.Normalized();
                } else {
                    auto axis = math::TryNormalize(q.RotateVector({0, 0, 1}));
                    if (axis.IsErr()) {
                        issue = "invalid world direction";
                    } else {
                        record.axis = axis.Unwrap();
                        record.rotation = q.Normalized();
                        record.cosInner = std::cos(light.innerHalfAngle);
                        record.cosOuter = std::cos(light.outerHalfAngle);
                    }
                }
            }
        }
        const char* consequence = "not rendered";
        if (!issue) {
            record.castsShadow = light.castsShadow;
            record.shadowDepthBias = light.shadowDepthBias;
            record.shadowNormalOffset = light.shadowNormalOffset;
            if (record.castsShadow && !scene::ValidateLocalLightShadowFields(
                                          record.shadowDepthBias, record.shadowNormalOffset)) {
                record.castsShadow = false;
                issue = "shadow bias multipliers must be finite and in [0, 4]";
                consequence = "shadows disabled";
            }
            if constexpr (!isRectangle) {
                if (scene::IsLocalLightSourceRadiusValid(light.sourceRadius)) {
                    record.sourceRadius = light.sourceRadius;
                } else if (!issue) {
                    issue = "source radius must be finite and in [0, 2] m";
                    consequence = "source radius disabled";
                }
            }
            data.hasLocalShadowLights |= record.enabled && record.castsShadow &&
                                         record.intensity > 0.0F && record.color != math::float3{};
            lights.push_back(record);
        }
        if (!issue)
            return;
        issues[record.id][slot] = issue;
        const auto previous = lastLocalLightIssues_.find(record.id);
        if (previous == lastLocalLightIssues_.end() || previous->second[slot] != issue) {
            duct::log::Write(duct::log::Level::Warn, kLogCategory, "%s %s %s: %s",
                             isRectangle ? "RectangleLight"
                             : isSpot    ? "SpotLight"
                                         : "PointLight",
                             core::FormatGuid(record.id).c_str(), consequence, issue);
        }
    };
    world_.ForEachEntityWith<const scene::PointLight, const scene::SceneId,
                             const scene::LocalToWorld>(
        [&](auto, const auto& light, const auto& id, const auto& transform) {
            collect(light, id, transform);
        });
    world_
        .ForEachEntityWith<const scene::SpotLight, const scene::SceneId, const scene::LocalToWorld>(
            [&](auto, const auto& light, const auto& id, const auto& transform) {
                collect(light, id, transform);
            });
    world_.ForEachEntityWith<const scene::RectangleLight, const scene::SceneId,
                             const scene::LocalToWorld>(
        [&](auto, const auto& light, const auto& id, const auto& transform) {
            collect(light, id, transform);
        });
    lastLocalLightIssues_ = std::move(issues);
    if (!lights.empty()) {
        std::ranges::sort(lights, [](const auto& a, const auto& b) {
            return std::tie(a.id.hi, a.id.lo, a.kind) < std::tie(b.id.hi, b.id.lo, b.kind);
        });
        data.localLights = std::make_shared<const std::vector<RenderLocalLight>>(std::move(lights));
    }
}

void RenderLightingSystem::OnUpdate() {
    const duct::scene::DirectionalLight* selectedLight = nullptr;
    const duct::scene::LocalToWorld* selectedTransform = nullptr;
    const scene::SceneId* selectedIdentity = nullptr;
    std::uint32_t lightCount = 0;

    world_.ForEachEntityWith<const duct::scene::DirectionalLight>(
        [&](duct::ecs::EntityHandle entity, const duct::scene::DirectionalLight& light) {
            ++lightCount;
            if (selectedLight == nullptr) {
                selectedLight = &light;
                selectedTransform = world_.TryGetComponent<duct::scene::LocalToWorld>(entity);
                selectedIdentity = world_.TryGetComponent<scene::SceneId>(entity);
            }
        });

    RenderLightingData data;
    CollectLocalLights(data);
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
    const auto normalizedDirection = duct::math::TryNormalize(
        selectedTransform ? selectedTransform->rotation.RotateVector({0.0F, 0.0F, -1.0F})
                          : duct::math::float3{});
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

    if (!scene::HasFiniteDirectionalLightFields(light)) {
        data.status = RenderLightingStatus::InvalidLightData;
        if (ShouldLogIssue(LoggedIssue::NonFiniteData, lightCount)) {
            duct::log::Write(duct::log::Level::Warn, kLogCategory,
                             "DirectionalLight has non-finite color, intensity, ambient strength, "
                             "or shadow settings; disabling "
                             "directional lighting until it changes");
        }
        world_.SetSingleton<RenderLightingData>(data);
        return;
    }

    bool clampedValues = false;
    data.color = light.color;
    if (HasNegativeFiniteChannel(data.color)) {
        data.color = ClampNonNegative(data.color);
        clampedValues = true;
    }

    data.intensity = light.intensity;
    data.volumetricScattering = scene::IsVolumetricScatteringValid(light.volumetricScattering)
                                    ? light.volumetricScattering
                                    : 0.0F;
    if (data.intensity < 0.0F) {
        data.intensity = 0.0F;
        clampedValues = true;
    }

    data.ambientStrength = light.ambientStrength;
    if (data.ambientStrength < 0.0F) {
        data.ambientStrength = 0.0F;
        clampedValues = true;
    }

    data.hasDirectionalLight = true;
    if (selectedIdentity)
        data.directionalEntity = selectedIdentity->value;
    data.castsShadow = light.castsShadow;
    // A nonpositive author distance has no shadow coverage; keep direct lighting alive.
    data.shadowDistance = std::max(light.shadowDistance, 0.0F);
    data.castsShadow &= data.shadowDistance > 0.0F;
    clampedValues |= light.shadowDistance <= 0.0F;
    data.shadowDepthBias = light.shadowDepthBias;
    data.shadowNormalOffset = light.shadowNormalOffset;
    if (data.shadowDepthBias < 0.0F || data.shadowNormalOffset < 0.0F) {
        data.shadowDepthBias = std::max(data.shadowDepthBias, 0.0F);
        data.shadowNormalOffset = std::max(data.shadowNormalOffset, 0.0F);
        clampedValues = true;
    }
    data.angularDiameter =
        std::clamp(light.angularDiameter, scene::kDirectionalLightAngularDiameterMin,
                   scene::kDirectionalLightAngularDiameterMax);
    clampedValues |= data.angularDiameter != light.angularDiameter;
    if (scene::IsContactShadowLengthValid(light.contactShadowLength))
        data.contactShadowLength = light.contactShadowLength;
    else
        clampedValues = true;
    if (light.lightShaftIntensity >= 0.0F && light.lightShaftIntensity <= 1.0F)
        data.lightShaftIntensity = light.lightShaftIntensity;
    else
        clampedValues = true;
    data.status =
        clampedValues ? RenderLightingStatus::InvalidLightData : RenderLightingStatus::Valid;
    data.directionTowardLight = normalizedDirection.Unwrap();

    if (clampedValues) {
        if (ShouldLogIssue(LoggedIssue::ValuesClamped, lightCount)) {
            duct::log::Write(
                duct::log::Level::Warn, kLogCategory,
                "DirectionalLight values are outside supported ranges; values are clamped, "
                "nonpositive shadow distance disables shadows; invalid contact length or "
                "light shaft intensity disables only that effect");
        }
    } else {
        ClearLoggedIssue();
    }

    world_.SetSingleton<RenderLightingData>(data);
}

} // namespace duct::scene_renderer
