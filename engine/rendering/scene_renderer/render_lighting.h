#pragma once

#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/math/quat.h"
#include "engine/core/math/vec3.h"
#include "engine/scene/components/light.h"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace duct::scene_renderer {

enum class RenderLightingStatus : std::uint8_t {
    NoLight,
    Valid,
    InvalidLightData,
    MultipleDirectionalLights,
};

enum class LocalLightKind : std::uint8_t { Point, Spot, Rectangle };

struct RenderLocalLight {
    core::SceneEntityId id;
    math::float3 position{};
    math::float3 axis{};
    math::float3 color{};
    float intensity = 0;
    float range = 0;
    float cosInner = 0;
    float cosOuter = 0;
    LocalLightKind kind = LocalLightKind::Point;
    bool enabled = false;
    bool baked = false;
    math::Quat rotation{};
    float width = 0;
    float height = 0;
    bool castsShadow = false;
    float shadowDepthBias = 1.0F;
    float shadowNormalOffset = 0.5F;
    float volumetricScattering = 1.0F;
    float sourceRadius = 0.0F;
};

// The same 16-word emitter record is consumed by clustered shading and lightmap baking.
[[nodiscard]] auto PackLocalLight(const RenderLocalLight& light, math::float3 position) noexcept
    -> std::array<std::uint32_t, 16>;

struct RenderLightingData {
    bool hasDirectionalLight = false;
    bool castsShadow = false;
    RenderLightingStatus status = RenderLightingStatus::NoLight;
    std::uint32_t directionalLightCount = 0;
    duct::math::float3 directionTowardLight{0.0F, 1.0F, 0.0F};
    duct::math::float3 color{1.0F, 1.0F, 1.0F};
    float intensity = 0.0F;
    float ambientStrength = 0.03F;
    float shadowDepthBias = 1.0F;
    float shadowNormalOffset = 1.0F;
    float shadowDistance = 100.0F;
    float angularDiameter = scene::kDirectionalLightDefaultAngularDiameter;
    // Shared by the immutable frames extracted from this world in the current capture.
    std::shared_ptr<const std::vector<RenderLocalLight>> localLights;
    bool hasLocalShadowLights = false;
    float volumetricScattering = 1.0F;
    float contactShadowLength = 0.0F;
    float lightShaftIntensity = 0.0F;
    core::SceneEntityId directionalEntity{};
    bool directionalLightHidden = false;
};

} // namespace duct::scene_renderer
