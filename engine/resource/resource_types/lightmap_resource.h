#pragma once

#include "engine/core/identity/artifact_id.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/math/vec4.h"
#include "engine/resource/asset_kind_registry.h"
#include "engine/resource/resource_base.h"
#include "engine/resource/resource_traits.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace duct::resource {

namespace asset_kind_ids {
inline const AssetKindId kSurfaceLightmap{"surface_lightmap"};
}

inline constexpr std::uint32_t kLightmapFormatVersion = 1;
inline constexpr std::uint32_t kMaxLightmapDimension = 4096;
inline constexpr std::uint32_t kMaxLightmapSurfaces = 64;

struct LightmapSurfaceDesc {
    core::SceneEntityId entity;
    core::AssetId mesh;
    core::ArtifactId artifact;
    math::float4 uvScaleBias{};
};

struct LightmapResourceDesc {
    core::AssetId sourceScene{};
    // Logical half page; the linear RGBA16F atlas is width × (2 * height).
    std::uint32_t width = 0, height = 0;
    std::string inputRevision;
    std::vector<core::AssetId> dependencies;
    std::vector<LightmapSurfaceDesc> surfaces;
    std::vector<std::byte> pixels;
};

class LightmapResource : public Resource {
  public:
    explicit LightmapResource(LightmapResourceDesc desc);
    [[nodiscard]] auto GetDesc() const noexcept -> const LightmapResourceDesc& { return desc_; }

  private:
    LightmapResourceDesc desc_;
};

[[nodiscard]] auto RegisterLightmapAssetKind(AssetKindRegistry& registry) -> Result<void>;
[[nodiscard]] auto IsValidLightmapUvScaleBias(math::float4 rect) noexcept -> bool;
[[nodiscard]] auto ValidateLightmap(const LightmapResourceDesc& desc) -> Result<void>;
[[nodiscard]] auto WriteLightmapToBytes(const LightmapResourceDesc& desc)
    -> Result<std::vector<std::byte>>;

} // namespace duct::resource

DUCT_RESOURCE_TRAITS(duct::resource::LightmapResource, "duct.resource.LightmapResource")
