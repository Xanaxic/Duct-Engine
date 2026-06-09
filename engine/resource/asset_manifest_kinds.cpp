#include "engine/resource/asset_manifest.h"

#include "engine/core/error/error_code.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <string>

namespace duct::resource {

auto ParseManifestAssetKind(std::string_view kind) -> Result<ManifestAssetKind> {
    if (kind == "mesh") {
        return Result<ManifestAssetKind>::Ok(ManifestAssetKind::Mesh);
    }
    if (kind == "material") {
        return Result<ManifestAssetKind>::Ok(ManifestAssetKind::Material);
    }
    if (kind == "albedo_texture") {
        return Result<ManifestAssetKind>::Ok(ManifestAssetKind::AlbedoTexture);
    }
    return Result<ManifestAssetKind>::Err(ErrorCode::InvalidData,
                                          "unknown kind '" + std::string(kind) + "'");
}

auto ManifestAssetKindName(ManifestAssetKind kind) noexcept -> std::string_view {
    switch (kind) {
    case ManifestAssetKind::Mesh:
        return "mesh";
    case ManifestAssetKind::Material:
        return "material";
    case ManifestAssetKind::AlbedoTexture:
        return "albedo_texture";
    case ManifestAssetKind::Unknown:
    default:
        return "unknown";
    }
}

auto ParseManifestDependencyUsage(std::string_view usage) -> Result<ManifestDependencyUsage> {
    if (usage == "albedo") {
        return Result<ManifestDependencyUsage>::Ok(ManifestDependencyUsage::Albedo);
    }
    return Result<ManifestDependencyUsage>::Err(ErrorCode::InvalidData,
                                                "unsupported usage '" + std::string(usage) + "'");
}

auto ManifestDependencyUsageName(ManifestDependencyUsage usage) noexcept -> std::string_view {
    switch (usage) {
    case ManifestDependencyUsage::Albedo:
        return "albedo";
    case ManifestDependencyUsage::Unknown:
    default:
        return "unknown";
    }
}

auto ResolveManifestAssetTypeHash(ManifestAssetKind kind, std::string_view typeName)
    -> Result<std::uint64_t> {
    if (kind == ManifestAssetKind::Mesh) {
        if (typeName != ResourceTraits<MeshResource>::GetTypeName()) {
            return Result<std::uint64_t>::Err(ErrorCode::InvalidData,
                                              "typeName does not match kind 'mesh': " +
                                                  std::string(typeName));
        }
        return Result<std::uint64_t>::Ok(ResourceTraits<MeshResource>::GetTypeHash());
    }
    if (kind == ManifestAssetKind::Material) {
        if (typeName != ResourceTraits<MaterialResource>::GetTypeName()) {
            return Result<std::uint64_t>::Err(ErrorCode::InvalidData,
                                              "typeName does not match kind 'material': " +
                                                  std::string(typeName));
        }
        return Result<std::uint64_t>::Ok(ResourceTraits<MaterialResource>::GetTypeHash());
    }
    if (kind == ManifestAssetKind::AlbedoTexture) {
        if (typeName != ResourceTraits<TextureResource>::GetTypeName()) {
            return Result<std::uint64_t>::Err(ErrorCode::InvalidData,
                                              "typeName does not match kind 'albedo_texture': " +
                                                  std::string(typeName));
        }
        return Result<std::uint64_t>::Ok(ResourceTraits<TextureResource>::GetTypeHash());
    }
    return Result<std::uint64_t>::Err(
        ErrorCode::InvalidData, "unknown kind '" + std::string(ManifestAssetKindName(kind)) + "'");
}

} // namespace duct::resource
