#include "engine/resource/asset_manifest.h"

#include "engine/core/error/error_code.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <string>

namespace duct::resource {

namespace {

[[nodiscard]] auto IsTextureKind(ManifestAssetKind kind) noexcept -> bool {
    switch (kind) {
    case ManifestAssetKind::BaseColorTexture:
    case ManifestAssetKind::NormalTexture:
    case ManifestAssetKind::MetallicRoughnessTexture:
    case ManifestAssetKind::EmissiveTexture:
    case ManifestAssetKind::BuiltinTexture:
    case ManifestAssetKind::OcclusionTexture:
        return true;
    case ManifestAssetKind::Mesh:
    case ManifestAssetKind::Material:
    case ManifestAssetKind::EnvironmentMap:
    case ManifestAssetKind::Unknown:
        return false;
    }
    return false;
}

} // namespace

auto ParseManifestAssetKind(std::string_view kind) -> Result<ManifestAssetKind> {
    if (kind == "mesh") {
        return Result<ManifestAssetKind>::Ok(ManifestAssetKind::Mesh);
    }
    if (kind == "material") {
        return Result<ManifestAssetKind>::Ok(ManifestAssetKind::Material);
    }
    if (kind == "albedo_texture") {
        return Result<ManifestAssetKind>::Ok(ManifestAssetKind::BaseColorTexture);
    }
    if (kind == "normal_texture") {
        return Result<ManifestAssetKind>::Ok(ManifestAssetKind::NormalTexture);
    }
    if (kind == "metallic_roughness_texture") {
        return Result<ManifestAssetKind>::Ok(ManifestAssetKind::MetallicRoughnessTexture);
    }
    if (kind == "emissive_texture") {
        return Result<ManifestAssetKind>::Ok(ManifestAssetKind::EmissiveTexture);
    }
    if (kind == "occlusion_texture") {
        return Result<ManifestAssetKind>::Ok(ManifestAssetKind::OcclusionTexture);
    }
    if (kind == "builtin_texture") {
        return Result<ManifestAssetKind>::Ok(ManifestAssetKind::BuiltinTexture);
    }
    if (kind == "environment_map") {
        return Result<ManifestAssetKind>::Ok(ManifestAssetKind::EnvironmentMap);
    }
    return Result<ManifestAssetKind>::Err(ErrorCode::InvalidData,
                                          "unknown kind '" + std::string(kind) + "'",
                                          duct::ErrorSubsystem::Asset);
}

auto ManifestAssetKindName(ManifestAssetKind kind) noexcept -> std::string_view {
    switch (kind) {
    case ManifestAssetKind::Mesh:
        return "mesh";
    case ManifestAssetKind::Material:
        return "material";
    case ManifestAssetKind::BaseColorTexture:
        return "albedo_texture";
    case ManifestAssetKind::NormalTexture:
        return "normal_texture";
    case ManifestAssetKind::MetallicRoughnessTexture:
        return "metallic_roughness_texture";
    case ManifestAssetKind::EmissiveTexture:
        return "emissive_texture";
    case ManifestAssetKind::OcclusionTexture:
        return "occlusion_texture";
    case ManifestAssetKind::BuiltinTexture:
        return "builtin_texture";
    case ManifestAssetKind::EnvironmentMap:
        return "environment_map";
    case ManifestAssetKind::Unknown:
    default:
        return "unknown";
    }
}

auto ParseManifestDependencyUsage(std::string_view usage) -> Result<ManifestDependencyUsage> {
    if (usage == "albedo") {
        return Result<ManifestDependencyUsage>::Ok(ManifestDependencyUsage::BaseColor);
    }
    if (usage == "normal") {
        return Result<ManifestDependencyUsage>::Ok(ManifestDependencyUsage::Normal);
    }
    if (usage == "metallic_roughness") {
        return Result<ManifestDependencyUsage>::Ok(ManifestDependencyUsage::MetallicRoughness);
    }
    if (usage == "occlusion") {
        return Result<ManifestDependencyUsage>::Ok(ManifestDependencyUsage::Occlusion);
    }
    if (usage == "emissive") {
        return Result<ManifestDependencyUsage>::Ok(ManifestDependencyUsage::Emissive);
    }
    return Result<ManifestDependencyUsage>::Err(ErrorCode::InvalidData,
                                                "unsupported usage '" + std::string(usage) + "'",
                                                duct::ErrorSubsystem::Asset);
}

auto ManifestDependencyUsageName(ManifestDependencyUsage usage) noexcept -> std::string_view {
    switch (usage) {
    case ManifestDependencyUsage::BaseColor:
        return "albedo";
    case ManifestDependencyUsage::Normal:
        return "normal";
    case ManifestDependencyUsage::MetallicRoughness:
        return "metallic_roughness";
    case ManifestDependencyUsage::Emissive:
        return "emissive";
    case ManifestDependencyUsage::Occlusion:
        return "occlusion";
    case ManifestDependencyUsage::Unknown:
    default:
        return "unknown";
    }
}

auto ResolveManifestAssetTypeHash(ManifestAssetKind kind, std::string_view typeName)
    -> Result<std::uint64_t> {
    if (kind == ManifestAssetKind::Mesh) {
        if (typeName != Traits<MeshResource>::GetTypeName()) {
            return Result<std::uint64_t>::Err(ErrorCode::InvalidData,
                                              "typeName does not match kind 'mesh': " +
                                                  std::string(typeName),
                                              duct::ErrorSubsystem::Asset);
        }
        return Result<std::uint64_t>::Ok(Traits<MeshResource>::GetTypeHash());
    }
    if (kind == ManifestAssetKind::Material) {
        if (typeName != Traits<MaterialResource>::GetTypeName()) {
            return Result<std::uint64_t>::Err(ErrorCode::InvalidData,
                                              "typeName does not match kind 'material': " +
                                                  std::string(typeName),
                                              duct::ErrorSubsystem::Asset);
        }
        return Result<std::uint64_t>::Ok(Traits<MaterialResource>::GetTypeHash());
    }
    if (IsTextureKind(kind)) {
        if (typeName != Traits<TextureResource>::GetTypeName()) {
            return Result<std::uint64_t>::Err(ErrorCode::InvalidData,
                                              "typeName does not match kind '" +
                                                  std::string(ManifestAssetKindName(kind)) +
                                                  "': " + std::string(typeName),
                                              duct::ErrorSubsystem::Asset);
        }
        return Result<std::uint64_t>::Ok(Traits<TextureResource>::GetTypeHash());
    }
    if (kind == ManifestAssetKind::EnvironmentMap) {
        if (typeName != Traits<EnvironmentResource>::GetTypeName()) {
            return Result<std::uint64_t>::Err(ErrorCode::InvalidData,
                                              "typeName does not match kind 'environment_map': " +
                                                  std::string(typeName),
                                              duct::ErrorSubsystem::Asset);
        }
        return Result<std::uint64_t>::Ok(Traits<EnvironmentResource>::GetTypeHash());
    }
    return Result<std::uint64_t>::Err(
        ErrorCode::InvalidData, "unknown kind '" + std::string(ManifestAssetKindName(kind)) + "'",
        duct::ErrorSubsystem::Asset);
}

} // namespace duct::resource
