#include "culling_system.h"
#include "engine/core/profiler/profiler.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/math/geometry.h"
#include "engine/jobs/jobs.h"

#include <algorithm>
#include <cstdint>
#include <utility>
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
    DUCT_PROFILE_SCOPE("Visibility", duct::profiler::Owner::Scene);
    ++generation_;

    ViewCullingResult result;
    result.generation = generation_;
    result.hasActiveCamera = view.hasActiveCamera;
    if (!view.hasActiveCamera || candidates.empty()) {
        return duct::Result<ViewCullingResult>::Ok(std::move(result));
    }

    const auto frustum = duct::math::BuildFrustumFromViewProjection(view.viewProjectionMatrix);
    std::vector<EntityVisibility> classifications(candidates.size());
    constexpr std::uint32_t kCullGrainSize = 64;
    const auto classify = [candidates, classified = classifications.data(),
                           frustum](std::uint32_t begin, std::uint32_t end) {
        DUCT_PROFILE_SCOPE("FrustumCull", profiler::Owner::Scene);
        for (std::uint32_t i = begin; i < end; ++i) {
            classified[i] = {candidates[i].entity, AabbVisible(candidates[i].worldBounds, frustum)};
        }
    };

    const auto count = static_cast<std::uint32_t>(candidates.size());
    // A single grain has no useful parallelism. Avoid queueing it only to wait in this view.
    if (candidates.size() <= kCullGrainSize && jobSystem_->IsInitialized()) {
        classify(0, count);
    } else {
        DUCT_TRY_ASSIGN(auto counter,
                        jobSystem_->ParallelFor(
                            {.count = count,
                             .body = [classify](jobs::JobContext&, std::uint32_t begin,
                                                std::uint32_t end) { classify(begin, end); },
                             .grainSize = kCullGrainSize,
                             .debugName = "FrustumCull"}));
        DUCT_PROFILE_SCOPE("Cull wait", profiler::Owner::Scene);
        DUCT_TRY(jobSystem_->Wait(counter));
    }

    return duct::Result<ViewCullingResult>::Ok(
        ViewCullingResult(generation_, view.hasActiveCamera, std::move(classifications)));
}

namespace {
auto EntityKey(duct::ecs::EntityHandle entity) noexcept -> std::uint64_t {
    return (static_cast<std::uint64_t>(entity.generation) << 32) | entity.index;
}
} // namespace

ViewCullingResult::ViewCullingResult(std::uint64_t frameGeneration, bool activeCamera,
                                     std::vector<EntityVisibility> classifications)
    : generation(frameGeneration), hasActiveCamera(activeCamera),
      classifications_(std::move(classifications)) {
    std::stable_sort(classifications_.begin(), classifications_.end(),
                     [](const EntityVisibility& left, const EntityVisibility& right) {
                         return EntityKey(left.entity) < EntityKey(right.entity);
                     });
    classifications_.erase(
        std::unique(classifications_.begin(), classifications_.end(),
                    [](const EntityVisibility& left, const EntityVisibility& right) {
                        return left.entity == right.entity;
                    }),
        classifications_.end());
}

auto ViewCullingResult::Find(duct::ecs::EntityHandle entity) const noexcept
    -> const EntityVisibility* {
    const auto entry =
        std::lower_bound(classifications_.begin(), classifications_.end(), EntityKey(entity),
                         [](const EntityVisibility& value, std::uint64_t key) {
                             return EntityKey(value.entity) < key;
                         });
    return entry != classifications_.end() && entry->entity == entity ? &*entry : nullptr;
}
auto ViewCullingResult::IsCulled(duct::ecs::EntityHandle entity) const noexcept -> bool {
    const auto* entry = Find(entity);
    return entry != nullptr && !entry->visible;
}
auto ViewCullingResult::IsClassifiedVisible(duct::ecs::EntityHandle entity) const noexcept -> bool {
    const auto* entry = Find(entity);
    return entry != nullptr && entry->visible;
}

} // namespace duct::scene_renderer
