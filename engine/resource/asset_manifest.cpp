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
    -> Result<AssetKindId> {
    switch (usage) {
    case ManifestDependencyUsage::BaseColor:
        return Result<AssetKindId>::Ok(duct::resource::asset_kind_ids::kBaseColorTexture);
    case ManifestDependencyUsage::Normal:
        return Result<AssetKindId>::Ok(duct::resource::asset_kind_ids::kNormalTexture);
    case ManifestDependencyUsage::MetallicRoughness:
        return Result<AssetKindId>::Ok(duct::resource::asset_kind_ids::kMetallicRoughnessTexture);
    case ManifestDependencyUsage::Occlusion:
        return Result<AssetKindId>::Ok(duct::resource::asset_kind_ids::kOcclusionTexture);
    case ManifestDependencyUsage::Emissive:
        return Result<AssetKindId>::Ok(duct::resource::asset_kind_ids::kEmissiveTexture);
    case ManifestDependencyUsage::Unknown:
    default:
        return Result<AssetKindId>::Err(ErrorCode::InvalidData, "unsupported usage",
                                        duct::ErrorSubsystem::Asset);
    }
}

} // namespace

auto ValidateAssetManifest(const AssetManifest& manifest, const AssetKindRegistry& kinds)
    -> Result<void> {
    if (manifest.manifestVersion != 3) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Unsupported manifest version: " +
                                     std::to_string(manifest.manifestVersion),
                                 duct::ErrorSubsystem::Asset);
    }

    if (manifest.assets.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "Manifest must contain at least one asset",
                                 duct::ErrorSubsystem::Asset);
    }

    struct KindSlotPair {
        AssetKindId kind{};
        std::uint32_t slot = 0;
        bool operator==(const KindSlotPair& other) const {
            return kind == other.kind && slot == other.slot;
        }
    };
    struct KindSlotPairHash {
        std::size_t operator()(const KindSlotPair& ksp) const noexcept {
            return std::hash<std::string>{}(ksp.kind.value) ^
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
                                     entryPrefix + "assetId must not be null",
                                     duct::ErrorSubsystem::Asset);
        }

        if (entry.artifactId.IsNull()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     entryPrefix + "artifactId must not be null",
                                     duct::ErrorSubsystem::Asset);
        }

        if (entry.typeName.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     entryPrefix + "typeName must be non-empty",
                                     duct::ErrorSubsystem::Asset);
        }

        if (entry.path.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData, entryPrefix + "path must be non-empty",
                                     duct::ErrorSubsystem::Asset);
        }

        if (entry.path.starts_with('/')) {
            return Result<void>::Err(ErrorCode::InvalidData, entryPrefix + "path must be relative",
                                     duct::ErrorSubsystem::Asset);
        }

        if (HasDriveQualifiedPath(entry.path)) {
            return Result<void>::Err(ErrorCode::InvalidData, entryPrefix + "path must be relative",
                                     duct::ErrorSubsystem::Asset);
        }

        if (entry.path.find('\\') != std::string::npos) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     entryPrefix + "path must use forward slashes",
                                     duct::ErrorSubsystem::Asset);
        }

        if (detail::ContainsParentTraversal(entry.path)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     entryPrefix + "path traversal not allowed",
                                     duct::ErrorSubsystem::Asset);
        }

        if (detail::HasEmptyPathComponents(entry.path)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     entryPrefix + "path must not contain empty components",
                                     duct::ErrorSubsystem::Asset);
        }

        if (entry.kind == duct::resource::AssetKindId{}) {
            return Result<void>::Err(ErrorCode::InvalidData, entryPrefix + "unknown kind",
                                     duct::ErrorSubsystem::Asset);
        }

        auto typeHashResult = kinds.ResolveTypeHash(entry.kind, entry.typeName);
        if (typeHashResult.IsErr()) {
            return duct::PropagateError(std::move(typeHashResult).TakeError(), entryPrefix);
        }

        if (!entriesByAssetId.emplace(entry.assetId, &entry).second) {
            return Result<void>::Err(ErrorCode::InvalidData, entryPrefix + "duplicate assetId",
                                     duct::ErrorSubsystem::Asset);
        }

        if (!seenPaths.insert(entry.path).second) {
            return Result<void>::Err(ErrorCode::InvalidData, entryPrefix + "duplicate path",
                                     duct::ErrorSubsystem::Asset);
        }

        KindSlotPair ksp{entry.kind, entry.slot};
        if (!seenKindSlots.insert(ksp).second) {
            return Result<void>::Err(ErrorCode::InvalidData, entryPrefix + "duplicate kind/slot",
                                     duct::ErrorSubsystem::Asset);
        }
    }

    if (!manifest.rootMeshAssetId.IsNull()) {
        const auto rootIt = entriesByAssetId.find(manifest.rootMeshAssetId);
        if (rootIt == entriesByAssetId.end()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "rootMeshAssetId references unknown asset",
                                     duct::ErrorSubsystem::Asset);
        }
        const auto& rootEntry = *rootIt->second;
        if (rootEntry.kind != duct::resource::asset_kind_ids::kMesh) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "rootMeshAssetId must reference a mesh asset",
                                     duct::ErrorSubsystem::Asset);
        }
        if (rootEntry.typeName != Traits<MeshResource>::GetTypeName()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "rootMeshAssetId typeName does not match MeshResource: " +
                                         rootEntry.typeName,
                                     duct::ErrorSubsystem::Asset);
        }
    }

    for (std::size_t i = 0; i < manifest.dependencies.size(); ++i) {
        const auto& dep = manifest.dependencies[i];
        auto depPrefix = "Dependency entry " + std::to_string(i) + ": ";

        const auto fromIt = entriesByAssetId.find(dep.fromAssetId);
        if (fromIt == entriesByAssetId.end()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     depPrefix + "fromAssetId not in assets",
                                     duct::ErrorSubsystem::Asset);
        }

        const auto toIt = entriesByAssetId.find(dep.toAssetId);
        if (toIt == entriesByAssetId.end()) {
            return Result<void>::Err(ErrorCode::InvalidData, depPrefix + "toAssetId not in assets",
                                     duct::ErrorSubsystem::Asset);
        }

        if (dep.fromAssetId == dep.toAssetId) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     depPrefix + "self-referencing dependency",
                                     duct::ErrorSubsystem::Asset);
        }

        const auto& fromEntry = *fromIt->second;
        const auto& toEntry = *toIt->second;
        auto expectedTextureKindResult = ExpectedTextureKindForUsage(dep.usage);
        if (expectedTextureKindResult.IsErr()) {
            return duct::PropagateError(std::move(expectedTextureKindResult).TakeError(),
                                        depPrefix);
        }
        const auto expectedTextureKind = std::move(expectedTextureKindResult).Unwrap();

        const bool packedOcclusion =
            dep.usage == ManifestDependencyUsage::Occlusion &&
            toEntry.kind == duct::resource::asset_kind_ids::kMetallicRoughnessTexture;
        if (fromEntry.kind != duct::resource::asset_kind_ids::kMaterial ||
            (toEntry.kind != expectedTextureKind && !packedOcclusion)) {
            return Result<void>::Err(ErrorCode::InvalidData, depPrefix + "invalid dependency shape",
                                     duct::ErrorSubsystem::Asset);
        }
    }

    return Result<void>::Ok();
}

} // namespace duct::resource
