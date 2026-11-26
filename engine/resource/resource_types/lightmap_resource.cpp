#include "lightmap_resource.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/io/vfs.h"
#include "engine/resource/resource_file_extensions.h"
#include "engine/resource/resource_types/lightmap_codec.h"

#include <cmath>
#include <utility>

namespace duct::resource {

LightmapResource::LightmapResource(LightmapResourceDesc desc)
    : Resource(Traits<LightmapResource>::GetTypeHash()), desc_(std::move(desc)) {}

auto RegisterLightmapAssetKind(AssetKindRegistry& registry) -> Result<void> {
    return registry.Register({asset_kind_ids::kSurfaceLightmap, "Surface Lightmap",
                              std::string(kLightmapFileExtension),
                              std::string(Traits<LightmapResource>::GetTypeName()),
                              Traits<LightmapResource>::GetTypeHash(), std::nullopt});
}

auto IsValidLightmapUvScaleBias(math::float4 r) noexcept -> bool {
    return std::isfinite(r.x) && std::isfinite(r.y) && std::isfinite(r.z) && std::isfinite(r.w) &&
           r.x > 0 && r.y > 0 && r.z >= 0 && r.w >= 0 && r.x + r.z <= 1 && r.y + r.w <= 1;
}

auto Traits<LightmapResource>::LoadFromVfs(const io::VFS& vfs, std::string_view path)
    -> Result<LightmapResource> {
    DUCT_TRY_ASSIGN(const auto resolved, vfs.ResolveFile(path));
    return OpenLightmapFile(resolved);
}

} // namespace duct::resource
