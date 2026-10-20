#include "render_reflection_probes.h"

#include "engine/core/error/result_macros.h"
#include "engine/ecs/world.h"
#include "engine/rendering/scene_renderer/loaded_resource_resolver.h"
#include "engine/resource/resource_types/reflection_probe_resource.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/components/scene_id.h"

#include <algorithm>
#include <utility>

namespace duct::scene_renderer {
namespace {
auto StableLess(const RenderReflectionProbe& a, const RenderReflectionProbe& b) -> bool {
    return a.sceneEntity.hi != b.sceneEntity.hi ? a.sceneEntity.hi < b.sceneEntity.hi
                                                : a.sceneEntity.lo < b.sceneEntity.lo;
}
auto Volume(const RenderReflectionProbe& probe) -> double {
    const auto& b = probe.worldBounds;
    return (static_cast<double>(b.max.x) - b.min.x) * (static_cast<double>(b.max.y) - b.min.y) *
           (static_cast<double>(b.max.z) - b.min.z);
}
auto DistanceSquared(const RenderReflectionProbe& probe, const math::float3& camera) -> double {
    const auto p = probe.capturePosition;
    const double x = static_cast<double>(p.x) - camera.x;
    const double y = static_cast<double>(p.y) - camera.y;
    const double z = static_cast<double>(p.z) - camera.z;
    return x * x + y * y + z * z;
}
} // namespace

auto ExtractReflectionProbes(const ecs::World& world, const resource::AssetRegistry& assets,
                             resource::Registry& resources,
                             std::span<const core::SceneEntityId> markers)
    -> Result<std::vector<RenderReflectionProbe>> {
    std::vector<RenderReflectionProbe> probes;
    auto result = Result<void>::Ok();
    world.ForEachEntityWith<const scene::ReflectionProbe>(
        [&](ecs::EntityHandle entity, const scene::ReflectionProbe& component) {
            if (result.IsErr())
                return;
            const auto* id = world.TryGetComponent<scene::SceneId>(entity);
            if (id == nullptr || id->value.IsNull()) {
                result = Result<void>::Err(ErrorCode::InvalidData,
                                           "Reflection probe requires a stable SceneEntityId",
                                           ErrorSubsystem::Rendering);
                return;
            }
            const bool marker = std::ranges::find(markers, id->value) != markers.end();
            if (component.reflection.IsNull() && !marker)
                return;
            RenderReflectionProbe probe{.sceneEntity = id->value,
                                        .priority = component.priority,
                                        .blendDistance = component.blendDistance};
            if (!component.reflection.IsNull()) {
                auto resolved = FindLoadedResourceRef(component.reflection, assets, resources);
                if (resolved.IsErr()) {
                    result =
                        duct::PropagateError(std::move(resolved).TakeError(),
                                             "Reflection probe " + core::FormatGuid(id->value) +
                                                 " asset resolve failed");
                    return;
                }
                probe.resource = resolved.Unwrap();
                auto loaded = resources.Get(probe.resource);
                if (loaded.IsErr()) {
                    result = Result<void>::Err(std::move(loaded).TakeError());
                    return;
                }
                result = resource::ValidateReflectionProbe(loaded.Unwrap().get().GetDesc());
                if (result.IsErr())
                    return;
                probe.status = ReflectionProbeStatus::Ready;
            }
            const auto* transform = world.TryGetComponent<scene::LocalToWorld>(entity);
            const auto volume = scene::ComputeReflectionProbeVolume(
                component, transform ? *transform : scene::LocalToWorld{});
            if (volume.invalid != scene::ReflectionProbeInvalidReason::None) {
                if (!marker)
                    return;
                probe.status = ReflectionProbeStatus::Invalid;
            }
            probe.capturePosition = volume.capturePosition;
            probe.worldBounds = volume.bounds;
            probes.push_back(probe);
        });
    DUCT_TRY(std::move(result));
    return Result<std::vector<RenderReflectionProbe>>::Ok(std::move(probes));
}

auto SelectViewReflectionProbes(std::span<const RenderReflectionProbe> probes,
                                const math::float3& camera) -> ViewReflectionProbes {
    std::vector<RenderReflectionProbe> candidates;
    for (const auto& probe : probes) {
        if (probe.status == ReflectionProbeStatus::Ready)
            candidates.push_back(probe);
    }
    if (candidates.empty())
        return {};
    std::ranges::sort(candidates, [&](const auto& a, const auto& b) {
        if (a.priority != b.priority)
            return a.priority > b.priority;
        const double da = DistanceSquared(a, camera), db = DistanceSquared(b, camera);
        return da != db ? da < db : StableLess(a, b);
    });
    ViewReflectionProbes selected;
    selected.candidateCount = static_cast<std::uint32_t>(candidates.size());
    selected.count = static_cast<std::uint32_t>(
        std::min(candidates.size(), static_cast<std::size_t>(render::kReflectionProbeSlots)));
    candidates.resize(selected.count);
    selected.probes = std::move(candidates);
    std::sort(selected.probes.begin(), selected.probes.begin() + selected.count,
              [](const auto& a, const auto& b) {
                  if (a.priority != b.priority)
                      return a.priority > b.priority;
                  const double va = Volume(a), vb = Volume(b);
                  return va != vb ? va < vb : StableLess(a, b);
              });
    return selected;
}

auto ReflectionProbeDrawMask(const ViewReflectionProbes& view, const math::AABB& bounds) noexcept
    -> std::uint32_t {
    std::uint32_t mask = 0;
    for (std::uint32_t i = 0; i < view.count; ++i) {
        const auto& box = view.probes[i].worldBounds;
        if (bounds.max.x >= box.min.x && bounds.min.x <= box.max.x && bounds.max.y >= box.min.y &&
            bounds.min.y <= box.max.y && bounds.max.z >= box.min.z && bounds.min.z <= box.max.z)
            mask |= 1U << i;
    }
    return mask;
}
} // namespace duct::scene_renderer
