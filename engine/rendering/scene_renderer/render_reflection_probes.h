#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/math/geometry.h"
#include "engine/rendering/render_core/render_indirect_lighting.h"
#include "engine/resource/resource_handle.h"

#include <span>
#include <vector>

namespace duct::ecs {
class World;
}
namespace duct::resource {
class AssetRegistry;
class Registry;
class ReflectionProbeResource;
} // namespace duct::resource

namespace duct::scene_renderer {

enum class ReflectionProbeStatus { NotBaked, Ready, Invalid };

struct RenderReflectionProbe {
    core::SceneEntityId sceneEntity{};
    math::float3 capturePosition{};
    math::AABB worldBounds{};
    std::int32_t priority = 0;
    float blendDistance = 0;
    ReflectionProbeStatus status = ReflectionProbeStatus::NotBaked;
    resource::Handle<resource::ReflectionProbeResource> resource{};
};

struct ViewReflectionProbes {
    // D02 order, after B02 has limited the candidate set.
    std::vector<RenderReflectionProbe> probes;
    std::uint32_t count = 0;
    std::uint32_t candidateCount = 0;
    [[nodiscard]] auto Overflowed() const noexcept -> bool {
        return candidateCount > render::kReflectionProbeSlots;
    }
};

[[nodiscard]] auto ExtractReflectionProbes(const ecs::World& world,
                                           const resource::AssetRegistry& assets,
                                           resource::Registry& resources,
                                           std::span<const core::SceneEntityId> markers = {},
                                           std::span<const RenderReflectionProbe> preview = {})
    -> Result<std::vector<RenderReflectionProbe>>;
[[nodiscard]] auto SelectViewReflectionProbes(std::span<const RenderReflectionProbe> probes,
                                              const math::float3& camera) -> ViewReflectionProbes;
[[nodiscard]] auto ReflectionProbeDrawMask(const ViewReflectionProbes& view,
                                           const math::AABB& worldBounds) noexcept -> std::uint32_t;

} // namespace duct::scene_renderer
