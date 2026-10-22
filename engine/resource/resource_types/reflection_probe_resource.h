#pragma once

#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/math/vec3.h"
#include "engine/resource/asset_kind_registry.h"
#include "engine/resource/resource_base.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <memory>
#include <span>
#include <string>
#include <vector>

namespace duct::resource {

namespace asset_kind_ids {
inline const AssetKindId kReflectionProbe{"reflection_probe"};
}

[[nodiscard]] auto RegisterReflectionProbeAssetKind(AssetKindRegistry& registry) -> Result<void>;

struct ReflectionProbeResourceDesc {
    core::SceneEntityId probeId{};
    math::float3 capturePosition{};
    math::float3 boxMin{-1.0F, -1.0F, -1.0F};
    math::float3 boxMax{1.0F, 1.0F, 1.0F};
    std::int32_t priority = 0;
    float blendDistance = 0.5F;
    std::uint32_t size = 0;
    std::uint32_t mipLevels = 0;
    TextureFormat format = TextureFormat::R16G16B16A16_SFloat;
    // +X,-X,+Y,-Y,+Z,-Z, face-major complete mip chains through 1x1.
    std::vector<std::byte> pixels{};
    core::AssetId sourceScene{};
    std::string sourceSceneRevision{};
    std::vector<core::AssetId> sourceAssets{};
};

using ReflectionProbeData = std::shared_ptr<const ReflectionProbeResourceDesc>;

class ReflectionProbeResource : public Resource {
  public:
    explicit ReflectionProbeResource(ReflectionProbeResourceDesc desc);
    explicit ReflectionProbeResource(ReflectionProbeData data);
    ReflectionProbeResource(ReflectionProbeResource&&) noexcept = default;
    auto operator=(ReflectionProbeResource&&) -> ReflectionProbeResource& = delete;

    [[nodiscard]] auto GetDesc() const noexcept -> const ReflectionProbeResourceDesc& {
        return *data_;
    }

  private:
    ReflectionProbeData data_;
};

[[nodiscard]] auto ValidateReflectionProbeVolume(const math::float3& capture,
                                                 const math::float3& boxMin,
                                                 const math::float3& boxMax, float blendDistance)
    -> Result<void>;
[[nodiscard]] auto ValidateReflectionProbe(const ReflectionProbeResourceDesc& desc) -> Result<void>;
[[nodiscard]] auto WriteReflectionProbeToBytes(const ReflectionProbeResource& probe)
    -> Result<std::vector<std::byte>>;

} // namespace duct::resource

DUCT_RESOURCE_TRAITS(duct::resource::ReflectionProbeResource,
                     "duct.resource.ReflectionProbeResource")
