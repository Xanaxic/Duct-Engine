#include "engine/resource/asset_manifest.h"

#include "engine/core/error/error_code.h"
#include "engine/resource/internal/asset_manifest_internal.h"
#include "engine/resource/resource_types/mesh_resource.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace duct::resource {

namespace {

[[nodiscard]] auto HasDriveQualifiedPath(std::string_view path) -> bool {
    return path.size() >= 2 && path[1] == ':' &&
           ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z'));
}

[[nodiscard]] auto ExpectedTextureKindForUsage(ManifestDependencyUsage usage)
    -> Result<ManifestAssetKind> {
    switch (usage) {
    case ManifestDependencyUsage::Albedo:
        return Result<ManifestAssetKind>::Ok(ManifestAssetKind::AlbedoTexture);
    case ManifestDependencyUsage::Normal:
        return Result<ManifestAssetKind>::Ok(ManifestAssetKind::NormalTexture);
    case ManifestDependencyUsage::MetallicRoughness:
        return Result<ManifestAssetKind>::Ok(ManifestAssetKind::MetallicRoughnessTexture);
    case ManifestDependencyUsage::Emissive:
        return Result<ManifestAssetKind>::Ok(ManifestAssetKind::EmissiveTexture);
    case ManifestDependencyUsage::Unknown:
    default:
        return Result<ManifestAssetKind>::Err(ErrorCode::InvalidData, "unsupported usage");
    }
}

} // namespace

auto ValidateAssetManifest(const AssetManifest& manifest) -> Result<void> {
    if (manifest.manifestVersion != 3) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Unsupported manifest version: " +
                                     std::to_string(manifest.manifestVersion));
    }

    if (manifest.assets.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Manifest must contain at least one asset");
    }

    struct KindSlotPair {
        ManifestAssetKind kind = ManifestAssetKind::Unknown;
        std::uint32_t slot = 0;
        bool operator==(const KindSlotPair& other) const {
            return kind == other.kind && slot == other.slot;
        }
    };
    struct KindSlotPairHash {
        std::size_t operator()(const KindSlotPair& ksp) const noexcept {
            return std::hash<std::uint8_t>{}(static_cast<std::uint8_t>(ksp.kind)) ^
                   (std::hash<std::uint32_t>{}(ksp.slot) << 1);
        }
    };

    std::unordered_map<duct::core::AssetId, const ManifestEntry*, duct::core::AssetIdHash>
        entriesByAssetId;
    entriesByAssetId.reserve(manifest.assets.size());
    std::unordered_set<std::string> seenPaths;
    seenPaths.reserve(manifest.assets.size());
    std::unordered_set<KindSlotPair, KindSlotPairHash> seenKindSlots;
    seenKindSlots.reserve(manifest.assets.size());

    for (std::size_t i = 0; i < manifest.assets.size(); ++i) {
        const auto& entry = manifest.assets[i];
        auto entryPrefix = "Asset entry " + std::to_string(i) + ": ";

        if (entry.assetId.IsNull()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     entryPrefix + "assetId must not be null");
        }

        if (entry.artifactId.IsNull()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     entryPrefix + "artifactId must not be null");
        }

        if (entry.typeName.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     entryPrefix + "typeName must be non-empty");
        }

        if (entry.path.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     entryPrefix + "path must be non-empty");
        }

        if (entry.path.starts_with('/')) {
            return Result<void>::Err(ErrorCode::InvalidData, entryPrefix + "path must be relative");
        }

        if (HasDriveQualifiedPath(entry.path)) {
            return Result<void>::Err(ErrorCode::InvalidData, entryPrefix + "path must be relative");
        }

        if (entry.path.find('\\') != std::string::npos) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     entryPrefix + "path must use forward slashes");
        }

        if (detail::ContainsParentTraversal(entry.path)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     entryPrefix + "path traversal not allowed");
        }

        if (detail::HasEmptyPathComponents(entry.path)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     entryPrefix + "path must not contain empty components");
        }

        if (entry.kind == ManifestAssetKind::Unknown) {
            return Result<void>::Err(ErrorCode::InvalidData, entryPrefix + "unknown kind");
        }

        auto typeHashResult = ResolveManifestAssetTypeHash(entry.kind, entry.typeName);
        if (typeHashResult.IsErr()) {
            return Result<void>::Err(typeHashResult.GetError(),
                                     entryPrefix + std::string(typeHashResult.GetMessage()));
        }

        if (!entriesByAssetId.emplace(entry.assetId, &entry).second) {
            return Result<void>::Err(ErrorCode::InvalidData, entryPrefix + "duplicate assetId");
        }

        if (!seenPaths.insert(entry.path).second) {
            return Result<void>::Err(ErrorCode::InvalidData, entryPrefix + "duplicate path");
        }

        KindSlotPair ksp{entry.kind, entry.slot};
        if (!seenKindSlots.insert(ksp).second) {
            return Result<void>::Err(ErrorCode::InvalidData, entryPrefix + "duplicate kind/slot");
        }
    }

    if (!manifest.rootMeshAssetId.IsNull()) {
        const auto rootIt = entriesByAssetId.find(manifest.rootMeshAssetId);
        if (rootIt == entriesByAssetId.end()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "rootMeshAssetId references unknown asset");
        }
        const auto& rootEntry = *rootIt->second;
        if (rootEntry.kind != ManifestAssetKind::Mesh) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "rootMeshAssetId must reference a mesh asset");
        }
        if (rootEntry.typeName != ResourceTraits<MeshResource>::GetTypeName()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "rootMeshAssetId typeName does not match MeshResource: " +
                                         rootEntry.typeName);
        }
    }

    for (std::size_t i = 0; i < manifest.dependencies.size(); ++i) {
        const auto& dep = manifest.dependencies[i];
        auto depPrefix = "Dependency entry " + std::to_string(i) + ": ";

        const auto fromIt = entriesByAssetId.find(dep.fromAssetId);
        if (fromIt == entriesByAssetId.end()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     depPrefix + "fromAssetId not in assets");
        }

        const auto toIt = entriesByAssetId.find(dep.toAssetId);
        if (toIt == entriesByAssetId.end()) {
            return Result<void>::Err(ErrorCode::InvalidData, depPrefix + "toAssetId not in assets");
        }

        if (dep.fromAssetId == dep.toAssetId) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     depPrefix + "self-referencing dependency");
        }

        const auto& fromEntry = *fromIt->second;
        const auto& toEntry = *toIt->second;
        auto expectedTextureKindResult = ExpectedTextureKindForUsage(dep.usage);
        if (expectedTextureKindResult.IsErr()) {
            return Result<void>::Err(expectedTextureKindResult.GetError(),
                                     depPrefix +
                                         std::string(expectedTextureKindResult.GetMessage()));
        }
        const auto expectedTextureKind = std::move(expectedTextureKindResult).Unwrap();

        if (fromEntry.kind != ManifestAssetKind::Material || toEntry.kind != expectedTextureKind) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     depPrefix + "invalid dependency shape");
        }
    }

    return Result<void>::Ok();
}

} // namespace duct::resource
