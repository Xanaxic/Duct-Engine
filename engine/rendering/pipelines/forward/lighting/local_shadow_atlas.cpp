#include "engine/rendering/pipelines/forward/local_shadow_atlas.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/math/epsilon.h"
#include "engine/rendering/render_assets/environment/cube_radiance.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <tuple>

namespace duct::render_pipeline_forward {
namespace {
using scene_renderer::LocalLightKind;
using scene_renderer::RenderLocalLight;

constexpr std::array<std::uint32_t, 4> kSizes{128, 256, 512, 1024};
using Tile = std::array<std::uint32_t, 4>;

struct BuddyAtlas {
    enum class Node : std::uint8_t { Free, Split, Full };
    // Complete quadtree from 4096 down to 128 inclusive.
    std::array<Node, 1365> nodes{};

    auto Allocate(std::uint32_t target, std::size_t node = 0, std::uint32_t x = 0,
                  std::uint32_t y = 0, std::uint32_t size = kLocalShadowAtlasSize)
        -> std::optional<Tile> {
        if (nodes[node] == Node::Full)
            return {};
        if (size == target) {
            if (nodes[node] != Node::Free)
                return {};
            nodes[node] = Node::Full;
            return Tile{x, y, size, kLocalShadowGutter};
        }
        const auto first = node * 4 + 1;
        const auto half = size / 2;
        for (std::uint32_t child = 0; child < 4; ++child) {
            auto tile = Allocate(target, first + child, x + (child & 1U) * half,
                                 y + (child >> 1U) * half, half);
            if (tile) {
                nodes[node] = std::ranges::all_of(std::span{nodes}.subspan(first, 4),
                                                  [](Node n) { return n == Node::Full; })
                                  ? Node::Full
                                  : Node::Split;
                return tile;
            }
        }
        return {};
    }
};

struct ScoringView {
    const LocalShadowView* view;
    math::Frustum frustum;
};

struct Candidate {
    LocalShadowKey key;
    std::size_t sourceIndex;
    std::size_t tier;
    std::uint32_t faces;
    std::uint32_t projection;
    float farDepth;
    double score;
};

auto Radius(const RenderLocalLight& light) -> float {
    return light.kind == LocalLightKind::Rectangle
               ? light.range + std::hypot(0.5F * light.width, 0.5F * light.height)
               : light.range;
}

auto SelectTier(double target, std::optional<std::size_t> previous) -> std::size_t {
    const auto boundary = [](std::size_t tier) {
        return std::sqrt(static_cast<double>(kSizes[tier]) * kSizes[tier + 1]);
    };
    if (!previous) {
        std::size_t tier = 0;
        while (tier + 1 < kSizes.size() && target >= boundary(tier))
            ++tier;
        return tier;
    }
    auto tier = *previous;
    while (tier + 1 < kSizes.size() && target > 1.2 * boundary(tier))
        ++tier;
    while (tier > 0 && target < boundary(tier - 1) / 1.2)
        --tier;
    return tier;
}

auto MakeFace(const RenderLocalLight& light, const Candidate& candidate, std::uint32_t face,
              Tile tile) -> Result<LocalShadowFaceRecord> {
    auto forward = render_assets::kCubeForward[face];
    auto up = render_assets::kCubeUp[face];
    float tangent = 1.0F;
    if (candidate.projection == 0) {
        forward = light.axis;
        up = light.rotation.RotateVector({0, 1, 0});
        if (math::LengthSquared(math::Cross(forward, up)) <= math::kEpsilon * math::kEpsilon)
            up = std::abs(forward.y) < 0.9F ? math::float3{0, 1, 0} : math::float3{1, 0, 0};
        tangent = std::tan(std::acos(std::clamp(light.cosOuter, 0.0F, 1.0F)));
    } else if (candidate.projection == 2) {
        forward = light.rotation.RotateVector(forward);
        up = light.rotation.RotateVector(up);
    }
    const auto farDepth = candidate.farDepth;
    const auto nearDepth =
        std::min(0.01F * farDepth, std::clamp(farDepth / 2048.0F, 0.00025F, 0.02F));
    const float expanded = tangent * static_cast<float>(tile[2]) /
                           static_cast<float>(tile[2] - 2 * kLocalShadowGutter);
    DUCT_TRY_ASSIGN(
        const auto projection,
        math::float4x4::TryPerspective(2.0F * std::atan(expanded), 1.0F, nearDepth, farDepth),
        "Local shadow face perspective");
    DUCT_TRY_ASSIGN(const auto view,
                    math::float4x4::TryLookAt(light.position, light.position + forward, up),
                    "Local shadow face orientation");
    return Result<LocalShadowFaceRecord>::Ok(
        {.logicalWorldToClip = projection * view,
         .tile = tile,
         .projection = {nearDepth, farDepth, expanded, expanded}});
}
} // namespace

auto PlanLocalShadows(std::span<const RenderLocalLight> lights,
                      std::span<const LocalShadowView> views,
                      std::span<const LocalShadowGrant> history) -> Result<LocalShadowPlan> {
    std::vector<ScoringView> active;
    for (const auto& view : views) {
        if (view.camera.hasActiveCamera && view.extent.width && view.extent.height) {
            active.push_back(
                {&view, math::BuildFrustumFromViewProjection(view.camera.viewProjectionMatrix)});
        }
    }
    std::vector<Candidate> candidates;
    for (std::size_t i = 0; i < lights.size(); ++i) {
        const auto& light = lights[i];
        if (!light.enabled || !light.castsShadow || light.intensity <= 0 ||
            light.color == math::float3{})
            continue;
        const auto radius = Radius(light);
        const bool rectangle = light.kind == LocalLightKind::Rectangle;
        const bool point = light.kind == LocalLightKind::Point;
        const bool wide =
            !point && !rectangle && light.cosOuter < std::cos(kSpotHemisphereHalfAngle);
        const std::uint32_t faces = point ? 6 : (wide || rectangle ? 5 : 1);
        const std::uint32_t projection = point ? 1 : (wide || rectangle ? 2 : 0);
        const double y = 0.2126 * std::max(light.color.x, 0.0F) +
                         0.7152 * std::max(light.color.y, 0.0F) +
                         0.0722 * std::max(light.color.z, 0.0F);
        const double j = y * light.intensity * (rectangle ? double{light.width} * light.height : 1);
        double bestScore = 0;
        double bestArea = 0;
        for (const auto& [view, frustum] : active) {
            if (std::ranges::any_of(frustum.planes, [&](const auto& plane) {
                    return SignedDistance(plane, light.position) < -radius;
                }))
                continue;
            const auto& camera = view->camera;
            const auto delta = light.position - camera.cameraPosition;
            const double d2 =
                double{delta.x} * delta.x + double{delta.y} * delta.y + double{delta.z} * delta.z;
            const double screen = static_cast<double>(view->extent.width) * view->extent.height;
            const double fy = 0.5 * view->extent.height * std::abs(camera.projectionMatrix.m[1][1]);
            double area;
            if (camera.projectionMatrix.m[2][3] == 0.0F) {
                const auto rp = fy * radius;
                area = std::min(screen, math::kPi * rp * rp);
            } else if (d2 <= double{radius} * radius) {
                area = screen;
            } else {
                const double a = std::asin(std::min(radius / std::sqrt(d2), 1.0));
                const double rp = fy * std::tan(a);
                area = std::min(screen, math::kPi * rp * rp);
            }
            const double score = area * (1 + std::log2(1 + j / std::max(d2, 0.01)));
            if (score > bestScore || (score == bestScore && area > bestArea)) {
                bestScore = score;
                bestArea = area;
            }
        }
        if (bestArea <= 0)
            continue;
        const LocalShadowKey key{light.id, light.kind};
        auto old = std::ranges::find(history, key, &LocalShadowGrant::key);
        std::optional<std::size_t> previous;
        if (old != history.end()) {
            previous =
                static_cast<std::size_t>(std::ranges::find(kSizes, old->tileSize) - kSizes.begin());
            bestScore *= 1.125;
        }
        candidates.push_back({key, i, SelectTier(std::sqrt(bestArea / faces), previous), faces,
                              projection, radius, bestScore});
    }
    std::ranges::sort(candidates, [](const Candidate& a, const Candidate& b) {
        if (a.score != b.score)
            return a.score > b.score;
        return std::tie(a.key.id.hi, a.key.id.lo, a.key.kind) <
               std::tie(b.key.id.hi, b.key.id.lo, b.key.kind);
    });

    LocalShadowPlan result;
    BuddyAtlas atlas;
    for (const auto& candidate : candidates) {
        ++result.stats.requested;
        if (result.grants.size() == kMaxLocalShadowLights) {
            result.rejected.push_back({candidate.key, LocalShadowRejection::LightBudget});
            continue;
        }
        if (result.faces.size() + candidate.faces > kMaxLocalShadowFaces) {
            result.rejected.push_back({candidate.key, LocalShadowRejection::FaceBudget});
            continue;
        }
        std::array<Tile, 6> tiles;
        auto tier = candidate.tier;
        bool granted = false;
        for (;;) {
            auto trial = atlas;
            std::uint32_t count = 0;
            for (; count < candidate.faces; ++count) {
                const auto tile = trial.Allocate(kSizes[tier]);
                if (!tile)
                    break;
                tiles[count] = *tile;
            }
            if (count == candidate.faces) {
                atlas = trial;
                granted = true;
                break;
            }
            if (tier == 0)
                break;
            --tier;
        }
        if (!granted) {
            result.rejected.push_back({candidate.key, LocalShadowRejection::AtlasFull});
            continue;
        }
        const auto& light = lights[candidate.sourceIndex];
        const bool rectangle = light.kind == LocalLightKind::Rectangle;
        const auto forward = light.rotation.RotateVector({0, 0, 1});
        result.grants.push_back({.key = candidate.key,
                                 .sourceIndex = candidate.sourceIndex,
                                 .firstFace = static_cast<std::uint32_t>(result.faces.size()),
                                 .faceCount = candidate.faces,
                                 .projectionKind = candidate.projection,
                                 .tileSize = kSizes[tier],
                                 .settings = {light.shadowDepthBias, light.shadowNormalOffset,
                                              rectangle ? light.width * .5F : light.sourceRadius,
                                              rectangle ? light.height * .5F : 0.0F},
                                 .emitterPlane = {forward.x, forward.y, forward.z,
                                                  -math::Dot(light.position, forward)}});
        for (std::uint32_t face = 0; face < candidate.faces; ++face) {
            DUCT_TRY_ASSIGN(auto record, MakeFace(light, candidate, face, tiles[face]));
            result.faces.push_back(record);
        }
        // The far corners of the expanded shadow frusta reach beyond the shading sphere.
        // Enclose them so the coarse test cannot change a face's conservative caster coverage.
        const auto projection = result.faces.back().projection;
        const float reach =
            projection.y * std::sqrt(1.0F + 2.0F * projection.z * projection.z) * 1.00001F;
        result.grants.back().casterSphere = {light.position.x, light.position.y, light.position.z,
                                             reach};
        result.stats.downgraded += tier != candidate.tier;
    }
    result.stats.granted = static_cast<std::uint32_t>(result.grants.size());
    result.stats.rejected = static_cast<std::uint32_t>(result.rejected.size());
    result.stats.allocatedFaces = static_cast<std::uint32_t>(result.faces.size());
    return Result<LocalShadowPlan>::Ok(std::move(result));
}

auto BuildLocalShadowMetadata(const LocalShadowPlan& plan, const LightClusterInput& cluster)
    -> LocalShadowMetadata {
    LocalShadowMetadata result;
    result.header[2] = kLocalShadowAtlasSize;
    for (std::size_t index = 0; index < cluster.sourceLightIndices.size(); ++index) {
        auto grant = std::ranges::find(plan.grants, cluster.sourceLightIndices[index],
                                       &LocalShadowGrant::sourceIndex);
        if (grant == plan.grants.end())
            continue;
        auto& light = result.lights[result.header[0]++];
        light.indices = {static_cast<std::uint32_t>(index), result.header[1],
                         (1U << grant->faceCount) - 1U, grant->projectionKind};
        light.settings = grant->settings;
        std::ranges::copy(std::span{plan.faces}.subspan(grant->firstFace, grant->faceCount),
                          result.faces.begin() + result.header[1]);
        result.header[1] += grant->faceCount;
    }
    return result;
}

namespace {
auto BoundsSupport(const math::AABB& bounds, math::float3 n) noexcept -> math::float3 {
    return {n.x >= 0 ? bounds.max.x : bounds.min.x, n.y >= 0 ? bounds.max.y : bounds.min.y,
            n.z >= 0 ? bounds.max.z : bounds.min.z};
}
} // namespace

auto LocalShadowLightIntersects(const LocalShadowGrant& grant, const math::AABB& bounds) noexcept
    -> bool {
    if (grant.key.kind == LocalLightKind::Rectangle) {
        const auto plane = grant.emitterPlane;
        const math::float3 n{plane.x, plane.y, plane.z};
        if (math::Dot(BoundsSupport(bounds, n), n) + plane.w <= 0.0F)
            return false;
    }
    const auto sphere = grant.casterSphere;
    const math::float3 center{sphere.x, sphere.y, sphere.z};
    const math::float3 closest{std::clamp(center.x, bounds.min.x, bounds.max.x),
                               std::clamp(center.y, bounds.min.y, bounds.max.y),
                               std::clamp(center.z, bounds.min.z, bounds.max.z)};
    return math::LengthSquared(center - closest) <= sphere.w * sphere.w;
}

auto LocalShadowCasterIntersects(const math::Frustum& frustum, const math::AABB& bounds) noexcept
    -> bool {
    return std::ranges::none_of(frustum.planes, [&](const auto& plane) {
        return SignedDistance(plane, BoundsSupport(bounds, plane.normal)) < 0.0F;
    });
}
} // namespace duct::render_pipeline_forward
