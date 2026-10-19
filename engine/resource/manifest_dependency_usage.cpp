#include "engine/resource/asset_manifest.h"

namespace duct::resource {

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

} // namespace duct::resource
