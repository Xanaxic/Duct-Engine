#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/geometry.h"
#include "engine/core/math/mat4.h"
#include "engine/rendering/scene_renderer/render_camera.h"

#include <array>
#include <cstdint>
#include <optional>
#include <span>

namespace duct::render_pipeline_forward {

inline constexpr std::uint32_t kShadowCascadeCount = 4;
inline constexpr std::uint32_t kShadowMapSize = 2048;
inline constexpr float kShadowBlendFraction = 0.15F;
inline constexpr float kShadowRadiusStep = 1.0F / 16.0F;

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // Each cascade keeps its matrix's required 16-byte alignment.
#endif
struct CascadeData {
    math::float4x4 shadowMatrix = math::float4x4::Identity();
    float splitDepth = 0;
    float texelWorld = 0;
    float depthRange = 0;
};

class CascadedShadowManager {
  public:
    [[nodiscard]] static auto CalculateSplitDepths(float nearPlane, float farPlane)
        -> Result<std::array<float, kShadowCascadeCount>>;
    // shadowDistance is finite and positive (RenderLightingSystem's boundary guarantee).
    // False means the distance ends before the view's near plane; no shadow passes are needed.
    [[nodiscard]] auto Update(const scene_renderer::RenderViewData& camera,
                              math::float3 directionTowardLight, float shadowDistance,
                              std::span<const math::AABB> casterBounds = {}) -> Result<bool>;
    [[nodiscard]] auto Cascades() const noexcept
        -> const std::array<CascadeData, kShadowCascadeCount>& {
        return cascades_;
    }
    [[nodiscard]] auto NearDepth() const noexcept -> float { return nearDepth_; }
    [[nodiscard]] auto ViewForward() const noexcept -> math::float3 { return viewForward_; }

  private:
    std::array<CascadeData, kShadowCascadeCount> cascades_{};
    math::float3 viewForward_{};
    float nearDepth_ = 0;
};
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

// Below the still water, sunlight travels along its refracted direction. The refracted shadow map
// is an orthographic depth atlas of camera-centred levels, side by side. Map columns and rows
// follow world X and Z where a ray crosses the still water; depth is the underwater path over
// kRefractedShadowPath, so geometry above the water lies before the near plane.
inline constexpr std::uint32_t kRefractedShadowLevels = 2;
inline constexpr std::uint32_t kRefractedShadowSize = 2048;
inline constexpr std::array<float, kRefractedShadowLevels> kRefractedShadowExtent{64.0F, 256.0F};
inline constexpr float kRefractedShadowPath = 64.0F;
struct RefractedShadow {
    std::array<math::float4x4, kRefractedShadowLevels> clipFromWorld{};
};
// No map exists while the sun is at or below the horizon.
[[nodiscard]] auto BuildRefractedShadow(math::float3 eye, float seaLevel, math::float3 towardLight)
    -> std::optional<RefractedShadow>;

} // namespace duct::render_pipeline_forward
