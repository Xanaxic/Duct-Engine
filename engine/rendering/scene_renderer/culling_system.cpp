#include "culling_system.h"

#include "engine/core/math/geometry.h"
#include "engine/jobs/jobs.h"

#include <cstdint>
#include <vector>

namespace {

[[nodiscard]] auto AabbVisible(const duct::math::AABB& aabb,
                               const duct::math::Frustum& frustum) noexcept -> bool {
    for (const auto& plane : frustum.planes) {
        const duct::math::float3 positive{
            plane.normal.x >= 0.0F ? aabb.max.x : aabb.min.x,
            plane.normal.y >= 0.0F ? aabb.max.y : aabb.min.y,
            plane.normal.z >= 0.0F ? aabb.max.z : aabb.min.z,
        };
        if (duct::math::SignedDistance(plane, positive) < 0.0F) {
            return false;
        }
    }
    return true;
}

} // namespace

namespace duct::scene_renderer {

CullingSystem::CullingSystem(duct::jobs::JobSystem& jobSystem) : jobSystem_(&jobSystem) {}

auto CullingSystem::Run(const RenderViewData& view, std::span<const CullingCandidate> candidates)
    -> duct::Result<ViewCullingResult> {
    ++generation_;

    ViewCullingResult result;
    result.generation = generation_;
    result.hasActiveCamera = view.hasActiveCamera;
    if (!view.hasActiveCamera || candidates.empty()) {
        return duct::Result<ViewCullingResult>::Ok(std::move(result));
    }

    const auto frustum = duct::math::BuildFrustumFromViewProjection(view.viewProjectionMatrix);
    std::vector<duct::math::AABB> bounds;
    bounds.reserve(candidates.size());
    for (const auto& candidate : candidates) {
        bounds.push_back(candidate.worldBounds);
    }

    std::vector<std::uint8_t> mask(bounds.size(), 1);
    jobs::ParallelForDesc desc;
    desc.count = static_cast<std::uint32_t>(bounds.size());
    desc.grainSize = 64;
    desc.debugName = "FrustumCull";
    const auto* boundsData = bounds.data();
    auto* maskData = mask.data();
    desc.body = [boundsData, maskData, frustum](jobs::JobContext&, std::uint32_t begin,
                                                std::uint32_t end) {
        for (std::uint32_t i = begin; i < end; ++i) {
            maskData[i] = AabbVisible(boundsData[i], frustum) ? 1 : 0;
        }
    };
    auto submit = jobSystem_->ParallelFor(std::move(desc));
    if (submit.IsErr()) {
        return duct::Result<ViewCullingResult>::Err(std::move(submit).TakeError());
    }
    auto waitResult = jobSystem_->Wait(submit.Unwrap());
    if (waitResult.IsErr()) {
        return duct::Result<ViewCullingResult>::Err(std::move(waitResult).TakeError());
    }

    result.visibleByEntity.reserve(candidates.size());
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        result.visibleByEntity.emplace(candidates[i].entity, mask[i] != 0);
    }
    return duct::Result<ViewCullingResult>::Ok(std::move(result));
}

} // namespace duct::scene_renderer
