#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/geometry.h"
#include "engine/rendering/pipelines/forward/forward_light_clusters.h"
#include "engine/rendering/render_core/render_ids.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace duct::render_pipeline_forward {

inline constexpr std::uint32_t kLocalShadowAtlasSize = 4096;
inline constexpr std::uint32_t kLocalShadowGutter = 10;
inline constexpr std::uint32_t kMaxLocalShadowLights = 64;
inline constexpr std::uint32_t kMaxLocalShadowFaces = 128;
inline constexpr float kSpotHemisphereHalfAngle = 75.0F * math::kPi / 180.0F;

struct LocalShadowKey {
    core::SceneEntityId id{};
    scene_renderer::LocalLightKind kind{};
    auto operator==(const LocalShadowKey&) const -> bool = default;
};

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // Aligned matrix ABI.
#endif
struct alignas(16) LocalShadowFaceRecord {
    math::float4x4 logicalWorldToClip{};
    std::array<std::uint32_t, 4> tile{};
    math::float4 projection{};
};

struct alignas(16) LocalShadowLightRecord {
    std::array<std::uint32_t, 4> indices{};
    math::float4 settings{};
};

struct alignas(16) LocalShadowMetadata {
    std::array<std::uint32_t, 4> header{};
    std::array<LocalShadowLightRecord, kMaxLocalShadowLights> lights{};
    std::array<LocalShadowFaceRecord, kMaxLocalShadowFaces> faces{};
};
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

static_assert(sizeof(LocalShadowFaceRecord) == 96);
static_assert(offsetof(LocalShadowFaceRecord, logicalWorldToClip) == 0);
static_assert(offsetof(LocalShadowFaceRecord, tile) == 64);
static_assert(offsetof(LocalShadowFaceRecord, projection) == 80);
static_assert(sizeof(LocalShadowLightRecord) == 32);
static_assert(offsetof(LocalShadowLightRecord, indices) == 0);
static_assert(offsetof(LocalShadowLightRecord, settings) == 16);
static_assert(sizeof(LocalShadowMetadata) == 14352);
static_assert(offsetof(LocalShadowMetadata, header) == 0);
static_assert(offsetof(LocalShadowMetadata, lights) == 16);
static_assert(offsetof(LocalShadowMetadata, faces) == 2064);

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // Camera matrices require 16-byte alignment.
#endif
struct LocalShadowView {
    scene_renderer::RenderViewData camera{};
    render::Extent2D extent{};
};

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

struct LocalShadowGrant {
    LocalShadowKey key{};
    std::size_t sourceIndex = 0;
    std::uint32_t firstFace = 0;
    std::uint32_t faceCount = 0;
    std::uint32_t projectionKind = 0;
    std::uint32_t tileSize = 0;
    math::float4 settings{};
    math::float4 emitterPlane{};
    math::float4 casterSphere{};
};

enum class LocalShadowRejection : std::uint8_t { LightBudget, FaceBudget, AtlasFull };
struct RejectedLocalShadow {
    LocalShadowKey key{};
    LocalShadowRejection reason{};
};

struct LocalShadowStatistics {
    std::uint32_t requested = 0;
    std::uint32_t granted = 0;
    std::uint32_t downgraded = 0;
    std::uint32_t rejected = 0;
    std::uint32_t allocatedFaces = 0;
    std::uint32_t drawnFaces = 0;
    std::uint32_t drawCalls = 0;
};

struct LocalShadowPlan {
    std::vector<LocalShadowGrant> grants;
    std::vector<LocalShadowFaceRecord> faces;
    std::vector<RejectedLocalShadow> rejected;
    LocalShadowStatistics stats;
};

[[nodiscard]] auto PlanLocalShadows(std::span<const scene_renderer::RenderLocalLight> lights,
                                    std::span<const LocalShadowView> views,
                                    std::span<const LocalShadowGrant> history = {})
    -> Result<LocalShadowPlan>;

[[nodiscard]] auto BuildLocalShadowMetadata(const LocalShadowPlan& plan,
                                            const LightClusterInput& cluster)
    -> LocalShadowMetadata;

[[nodiscard]] auto LocalShadowCasterIntersects(const math::Frustum& frustum,
                                               const math::AABB& bounds) noexcept -> bool;
[[nodiscard]] auto LocalShadowLightIntersects(const LocalShadowGrant& grant,
                                              const math::AABB& bounds) noexcept -> bool;

} // namespace duct::render_pipeline_forward
