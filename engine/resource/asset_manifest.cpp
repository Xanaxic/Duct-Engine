#include "engine/resource/asset_manifest.h"

#include "engine/core/error/error_code.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace duct::resource {

namespace {

[[nodiscard]] auto SplitPathComponents(std::string_view path) -> std::vector<std::string_view> {
    std::vector<std::string_view> components;
    std::size_t start = 0;
    while (start < path.size()) {
        auto slashPos = path.find('/', start);
        if (slashPos == std::string_view::npos) {
            components.push_back(path.substr(start));
            break;
        }
        components.push_back(path.substr(start, slashPos - start));
        start = slashPos + 1;
    }
    return components;
}

[[nodiscard]] auto HasEmptyPathComponents(std::string_view path) -> bool {
    // Check for leading / (empty first component) or consecutive / or trailing /
    if (path.empty()) {
        return true;
    }
    if (path.front() == '/' || path.back() == '/') {
        return true;
    }
    return path.find("//") != std::string_view::npos;
}

[[nodiscard]] auto ContainsParentTraversal(std::string_view path) -> bool {
    auto components = SplitPathComponents(path);
    return std::any_of(components.begin(), components.end(),
                       [](std::string_view c) { return c == ".."; });
}

[[nodiscard]] auto ValidateVirtualRoot(std::string_view virtualRoot) -> Result<void> {
    if (virtualRoot.empty()) {
        return Result<void>::Err(ErrorCode::InvalidPath, "Virtual root must not be empty");
    }
    if (!virtualRoot.starts_with('/')) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "Virtual root must start with '/': " + std::string(virtualRoot));
    }
    if (virtualRoot.find('\\') != std::string_view::npos) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "Virtual root must not contain backslashes: " +
                                     std::string(virtualRoot));
    }
    // Allow root "/" alone
    if (virtualRoot == "/") {
        return Result<void>::Ok();
    }
    if (ContainsParentTraversal(virtualRoot)) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "Virtual root must not contain '..': " +
                                     std::string(virtualRoot));
    }
    if (HasEmptyPathComponents(virtualRoot.substr(1))) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "Virtual root must not contain empty components: " +
                                     std::string(virtualRoot));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto JoinVfsPath(std::string_view virtualRoot, std::string_view relPath)
    -> std::string {
    if (virtualRoot.ends_with('/')) {
        std::string result{virtualRoot};
        result.append(relPath);
        return result;
    }
    std::string result{virtualRoot};
    result.push_back('/');
    result.append(relPath);
    return result;
}

/// Resolve the registered type hash from a kind/typeName pair using the v0 whitelist.
/// Returns 0 with error if unknown.
[[nodiscard]] auto ResolveManifestTypeHash(std::string_view kind, std::string_view typeName)
    -> Result<std::uint64_t> {
    if (kind == "mesh") {
        if (typeName != ResourceTraits<MeshResource>::GetTypeName()) {
            return Result<std::uint64_t>::Err(
                ErrorCode::InvalidData,
                "typeName does not match kind 'mesh': " + std::string(typeName));
        }
        return Result<std::uint64_t>::Ok(ResourceTraits<MeshResource>::GetTypeHash());
    }
    if (kind == "material") {
        if (typeName != ResourceTraits<MaterialResource>::GetTypeName()) {
            return Result<std::uint64_t>::Err(
                ErrorCode::InvalidData,
                "typeName does not match kind 'material': " + std::string(typeName));
        }
        return Result<std::uint64_t>::Ok(ResourceTraits<MaterialResource>::GetTypeHash());
    }
    if (kind == "albedo_texture") {
        if (typeName != ResourceTraits<TextureResource>::GetTypeName()) {
            return Result<std::uint64_t>::Err(
                ErrorCode::InvalidData,
                "typeName does not match kind 'albedo_texture': " +
                    std::string(typeName));
        }
        return Result<std::uint64_t>::Ok(ResourceTraits<TextureResource>::GetTypeHash());
    }
    return Result<std::uint64_t>::Err(ErrorCode::InvalidData,
                                      "unknown kind '" + std::string(kind) + "'");
}

[[nodiscard]] auto FindEntryByAssetId(const std::vector<ManifestEntry>& assets,
                                      duct::core::AssetId id) -> const ManifestEntry* {
    for (const auto& entry : assets) {
        if (entry.assetId == id) {
            return &entry;
        }
    }
    return nullptr;
}

} // namespace

auto ValidateAssetManifest(const AssetManifest& manifest) -> Result<void> {
    // Rule 3: version must be 1
    if (manifest.manifestVersion != 1) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Unsupported manifest version: " +
                                     std::to_string(manifest.manifestVersion));
    }

    // Rule 5: assets must be non-empty
    if (manifest.assets.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Manifest must contain at least one asset");
    }

    // Structural validation for each asset entry
    struct KindSlotPair {
        std::string kind;
        std::uint32_t slot;
        bool operator==(const KindSlotPair& other) const {
            return kind == other.kind && slot == other.slot;
        }
    };
    struct KindSlotPairHash {
        std::size_t operator()(const KindSlotPair& ksp) const noexcept {
            return std::hash<std::string>{}(ksp.kind) ^
                   (std::hash<std::uint32_t>{}(ksp.slot) << 1);
        }
    };

    // Pass 1: per-entry field validations (rules 6b, 8a-8k)
    for (std::size_t i = 0; i < manifest.assets.size(); ++i) {
        const auto& entry = manifest.assets[i];
        auto entryPrefix = "Asset entry " + std::to_string(i) + ": ";

        // Rule 6b: AssetId must be non-null
        if (entry.assetId.IsNull()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     entryPrefix + "assetId must not be null");
        }

        // Rule 8c: typeName must be non-empty
        if (entry.typeName.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     entryPrefix + "typeName must be non-empty");
        }

        // Rule 8d: path must be non-empty
        if (entry.path.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     entryPrefix + "path must be non-empty");
        }

        // Rule 8e: path must be relative (no leading /)
        if (entry.path.starts_with('/')) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     entryPrefix + "path must be relative");
        }

        // Rule 8g: no backslashes
        if (entry.path.find('\\') != std::string::npos) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     entryPrefix + "path must use forward slashes");
        }

        // Rule 8f: no ".." traversal (component-level check)
        if (ContainsParentTraversal(entry.path)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     entryPrefix + "path traversal not allowed");
        }

        // Rule 8h: no empty components (consecutive or trailing /)
        if (HasEmptyPathComponents(entry.path)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     entryPrefix + "path must not contain empty components");
        }

        // Rule 8i: kind must be one of the v0 whitelist
        if (entry.kind != "mesh" && entry.kind != "material" && entry.kind != "albedo_texture") {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     entryPrefix + "unknown kind '" + entry.kind + "'");
        }

        // Rule 8k: typeName must match kind per v0 whitelist
        auto typeHashResult = ResolveManifestTypeHash(entry.kind, entry.typeName);
        if (typeHashResult.IsErr()) {
            return Result<void>::Err(typeHashResult.GetError(),
                                     entryPrefix + std::string(typeHashResult.GetMessage()));
        }
    }

    // Pass 2: duplicate checks (rules 9-11)
    std::unordered_set<duct::core::AssetId, duct::core::AssetIdHash> seenAssetIds;
    std::unordered_set<std::string> seenPaths;
    std::unordered_set<KindSlotPair, KindSlotPairHash> seenKindSlots;

    for (std::size_t i = 0; i < manifest.assets.size(); ++i) {
        const auto& entry = manifest.assets[i];
        auto entryPrefix = "Asset entry " + std::to_string(i) + ": ";

        // Rule 9: No duplicate AssetIds
        if (seenAssetIds.contains(entry.assetId)) {
            return Result<void>::Err(ErrorCode::InvalidData, entryPrefix + "duplicate assetId");
        }
        seenAssetIds.insert(entry.assetId);

        // Rule 10: No duplicate paths
        if (seenPaths.contains(entry.path)) {
            return Result<void>::Err(ErrorCode::InvalidData, entryPrefix + "duplicate path");
        }
        seenPaths.insert(entry.path);

        // Rule 11: No duplicate kind/slot pairs
        KindSlotPair ksp{entry.kind, entry.slot};
        if (seenKindSlots.contains(ksp)) {
            return Result<void>::Err(ErrorCode::InvalidData, entryPrefix + "duplicate kind/slot");
        }
        seenKindSlots.insert(ksp);
    }

    // Rule 6/7/8: rootMeshAssetId validation
    if (!manifest.rootMeshAssetId.IsNull()) {
        const auto* rootEntry = FindEntryByAssetId(manifest.assets, manifest.rootMeshAssetId);
        if (!rootEntry) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "rootMeshAssetId references unknown asset");
        }
        if (rootEntry->kind != "mesh") {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "rootMeshAssetId must reference a mesh asset");
        }
        if (rootEntry->typeName != ResourceTraits<MeshResource>::GetTypeName()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "rootMeshAssetId typeName does not match MeshResource: " +
                    rootEntry->typeName);
        }
    }

    // Dependency validation
    for (std::size_t i = 0; i < manifest.dependencies.size(); ++i) {
        const auto& dep = manifest.dependencies[i];
        auto depPrefix = "Dependency entry " + std::to_string(i) + ": ";

        // Rule 12b: fromAssetId must exist
        const auto* fromEntry = FindEntryByAssetId(manifest.assets, dep.fromAssetId);
        if (!fromEntry) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     depPrefix + "fromAssetId not in assets");
        }

        // Rule 12c: toAssetId must exist
        const auto* toEntry = FindEntryByAssetId(manifest.assets, dep.toAssetId);
        if (!toEntry) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     depPrefix + "toAssetId not in assets");
        }

        // Rule 12d: no self-referencing
        if (dep.fromAssetId == dep.toAssetId) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     depPrefix + "self-referencing dependency");
        }

        // Rule 12e: usage must be "albedo"
        if (dep.usage != "albedo") {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     depPrefix + "unsupported usage '" + dep.usage + "'");
        }

        // Rule 12f: shape must be material → albedo_texture
        if (fromEntry->kind != "material" || toEntry->kind != "albedo_texture") {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     depPrefix + "invalid dependency shape");
        }
    }

    return Result<void>::Ok();
}

auto RegisterManifestAssets(const AssetManifest& manifest, AssetRegistry& registry,
                            std::string_view virtualRoot) -> Result<std::size_t> {
    // Validate virtualRoot
    auto rootResult = ValidateVirtualRoot(virtualRoot);
    if (rootResult.IsErr()) {
        return Result<std::size_t>::Err(rootResult.GetError(),
                                        std::string(rootResult.GetMessage()));
    }

    std::size_t newlyRegistered = 0;

    for (const auto& entry : manifest.assets) {
        // Resolve type hash from v0 whitelist
        auto typeHashResult = ResolveManifestTypeHash(entry.kind, entry.typeName);
        if (typeHashResult.IsErr()) {
            return Result<std::size_t>::Err(typeHashResult.GetError(),
                                            std::string(typeHashResult.GetMessage()));
        }
        std::uint64_t typeHash = std::move(typeHashResult).Unwrap();

        // Join virtualRoot + entry.path to form VFS key
        auto vfsPath = JoinVfsPath(virtualRoot, entry.path);

        // Check if already registered
        if (registry.IsRegistered(entry.assetId)) {
            auto existingPathResult = registry.GetPath(entry.assetId);
            auto existingHashResult = registry.GetRegisteredTypeHash(entry.assetId);

            if (existingPathResult.IsErr() || existingHashResult.IsErr()) {
                return Result<std::size_t>::Err(
                    ErrorCode::AlreadyExists,
                    "Failed to inspect existing registration for AssetId");
            }

            std::string_view existingPath = std::move(existingPathResult).Unwrap();
            std::uint64_t existingHash = std::move(existingHashResult).Unwrap();

            if (existingPath == vfsPath && existingHash == typeHash) {
                // Idempotent: same data, skip
                continue;
            }
            return Result<std::size_t>::Err(
                ErrorCode::AlreadyExists,
                "Asset is already registered with different path or type hash");
        }

        // Register the asset
        auto registerResult = registry.RegisterAsset(entry.assetId, std::move(vfsPath), typeHash);
        if (registerResult.IsErr()) {
            return Result<std::size_t>::Err(registerResult.GetError(),
                                            std::string(registerResult.GetMessage()));
        }
        ++newlyRegistered;
    }

    return Result<std::size_t>::Ok(newlyRegistered);
}

} // namespace duct::resource
