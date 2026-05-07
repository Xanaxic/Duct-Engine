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
#include <unordered_map>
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
                                 "Virtual root must not contain '..': " + std::string(virtualRoot));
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

[[nodiscard]] auto ResolveManifestTypeHash(ManifestAssetKind kind, std::string_view typeName)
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

} // namespace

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

        if (entry.path.find('\\') != std::string::npos) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     entryPrefix + "path must use forward slashes");
        }

        if (ContainsParentTraversal(entry.path)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     entryPrefix + "path traversal not allowed");
        }

        if (HasEmptyPathComponents(entry.path)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     entryPrefix + "path must not contain empty components");
        }

        if (entry.kind == ManifestAssetKind::Unknown) {
            return Result<void>::Err(ErrorCode::InvalidData, entryPrefix + "unknown kind");
        }

        auto typeHashResult = ResolveManifestTypeHash(entry.kind, entry.typeName);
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

        if (dep.usage != ManifestDependencyUsage::Albedo) {
            return Result<void>::Err(ErrorCode::InvalidData, depPrefix + "unsupported usage");
        }

        const auto& fromEntry = *fromIt->second;
        const auto& toEntry = *toIt->second;
        if (fromEntry.kind != ManifestAssetKind::Material ||
            toEntry.kind != ManifestAssetKind::AlbedoTexture) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     depPrefix + "invalid dependency shape");
        }
    }

    return Result<void>::Ok();
}

auto RegisterManifestAssets(const AssetManifest& manifest, AssetRegistry& registry,
                            std::string_view virtualRoot) -> Result<std::size_t> {
    auto rootResult = ValidateVirtualRoot(virtualRoot);
    if (rootResult.IsErr()) {
        return Result<std::size_t>::Err(rootResult.GetError(),
                                        std::string(rootResult.GetMessage()));
    }

    auto validationResult = ValidateAssetManifest(manifest);
    if (validationResult.IsErr()) {
        return Result<std::size_t>::Err(validationResult.GetError(),
                                        std::string(validationResult.GetMessage()));
    }

    struct RegistrationPlan {
        duct::core::AssetId assetId{};
        std::string vfsPath{};
        std::uint64_t typeHash = 0;
        bool shouldRegister = false;
    };

    std::vector<RegistrationPlan> plans;
    plans.reserve(manifest.assets.size());

    // Preflight every entry before mutating the registry so failures leave no partial state.
    for (const auto& entry : manifest.assets) {
        auto typeHashResult = ResolveManifestTypeHash(entry.kind, entry.typeName);
        if (typeHashResult.IsErr()) {
            return Result<std::size_t>::Err(typeHashResult.GetError(),
                                            std::string(typeHashResult.GetMessage()));
        }
        std::uint64_t typeHash = std::move(typeHashResult).Unwrap();
        auto vfsPath = JoinVfsPath(virtualRoot, entry.path);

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
                plans.push_back(
                    RegistrationPlan{entry.assetId, std::move(vfsPath), typeHash, false});
                continue;
            }
            return Result<std::size_t>::Err(
                ErrorCode::AlreadyExists,
                "Asset is already registered with different path or type hash");
        }

        auto existingPathOwnerResult = registry.GetAssetIdForPath(vfsPath);
        if (existingPathOwnerResult.IsOk()) {
            return Result<std::size_t>::Err(
                ErrorCode::AlreadyExists, "VFS path is already registered for a different AssetId");
        }
        if (existingPathOwnerResult.GetError() != ErrorCode::AssetNotFound) {
            return Result<std::size_t>::Err(existingPathOwnerResult.GetError(),
                                            std::string(existingPathOwnerResult.GetMessage()));
        }

        plans.push_back(RegistrationPlan{entry.assetId, std::move(vfsPath), typeHash, true});
    }

    std::size_t newlyRegistered = 0;
    for (auto& plan : plans) {
        if (!plan.shouldRegister) {
            continue;
        }
        auto registerResult =
            registry.RegisterAsset(plan.assetId, std::move(plan.vfsPath), plan.typeHash);
        if (registerResult.IsErr()) {
            return Result<std::size_t>::Err(registerResult.GetError(),
                                            std::string(registerResult.GetMessage()));
        }
        ++newlyRegistered;
    }

    return Result<std::size_t>::Ok(newlyRegistered);
}

auto MountAssetManifest(const AssetManifest& manifest, AssetRegistry& registry,
                        const ManifestMountDesc& desc) -> Result<ManifestMountResult> {
    auto rootResult = ValidateVirtualRoot(desc.virtualRoot);
    if (rootResult.IsErr()) {
        return Result<ManifestMountResult>::Err(rootResult.GetError(),
                                                std::string(rootResult.GetMessage()));
    }

    auto validationResult = ValidateAssetManifest(manifest);
    if (validationResult.IsErr()) {
        return Result<ManifestMountResult>::Err(validationResult.GetError(),
                                                std::string(validationResult.GetMessage()));
    }

    ManifestMountResult result;
    result.rootMeshAssetId = manifest.rootMeshAssetId;
    result.assets.reserve(manifest.assets.size());

    struct PlannedEntry {
        duct::core::AssetId assetId{};
        std::string vfsPath{};
        std::uint64_t typeHash = 0;
        ManifestAssetKind kind = ManifestAssetKind::Unknown;
        std::uint32_t slot = 0;
        bool newlyRegistered = false;
    };

    std::vector<PlannedEntry> planned;
    planned.reserve(manifest.assets.size());

    // Preflight every entry before mutating the registry.
    for (const auto& entry : manifest.assets) {
        auto typeHashResult = ResolveManifestTypeHash(entry.kind, entry.typeName);
        if (typeHashResult.IsErr()) {
            return Result<ManifestMountResult>::Err(typeHashResult.GetError(),
                                                    std::string(typeHashResult.GetMessage()));
        }
        std::uint64_t typeHash = std::move(typeHashResult).Unwrap();
        auto vfsPath = JoinVfsPath(desc.virtualRoot, entry.path);

        PlannedEntry plan{entry.assetId, std::move(vfsPath), typeHash,
                          entry.kind,    entry.slot,         false};

        if (registry.IsRegistered(entry.assetId)) {
            auto existingPathResult = registry.GetPath(entry.assetId);
            auto existingHashResult = registry.GetRegisteredTypeHash(entry.assetId);

            if (existingPathResult.IsErr() || existingHashResult.IsErr()) {
                return Result<ManifestMountResult>::Err(
                    ErrorCode::AlreadyExists,
                    "Failed to inspect existing registration for AssetId");
            }

            std::string_view existingPath = std::move(existingPathResult).Unwrap();
            std::uint64_t existingHash = std::move(existingHashResult).Unwrap();

            if (existingPath == plan.vfsPath && existingHash == plan.typeHash) {
                if (desc.allowIdempotent) {
                    // Same path and typeHash with allowIdempotent: skip as already present.
                    plan.newlyRegistered = false;
                } else {
                    return Result<ManifestMountResult>::Err(
                        ErrorCode::AlreadyExists,
                        "Asset is already registered and allowIdempotent is false");
                }
            } else {
                return Result<ManifestMountResult>::Err(
                    ErrorCode::AlreadyExists,
                    "Asset is already registered with different path or type hash");
            }
        } else {
            auto existingPathOwnerResult = registry.GetAssetIdForPath(plan.vfsPath);
            if (existingPathOwnerResult.IsOk()) {
                return Result<ManifestMountResult>::Err(
                    ErrorCode::AlreadyExists,
                    "VFS path is already registered for a different AssetId");
            }
            if (existingPathOwnerResult.GetError() != ErrorCode::AssetNotFound) {
                return Result<ManifestMountResult>::Err(
                    existingPathOwnerResult.GetError(),
                    std::string(existingPathOwnerResult.GetMessage()));
            }
            plan.newlyRegistered = true;
        }

        planned.push_back(std::move(plan));
    }

    // Insert planned new entries.
    for (auto& plan : planned) {
        auto vfsPathForResult = plan.vfsPath;

        if (plan.newlyRegistered) {
            auto registerResult =
                registry.RegisterAsset(plan.assetId, std::move(plan.vfsPath), plan.typeHash);
            if (registerResult.IsErr()) {
                return Result<ManifestMountResult>::Err(registerResult.GetError(),
                                                        std::string(registerResult.GetMessage()));
            }
            ++result.registeredCount;
        } else {
            ++result.alreadyPresentCount;
        }

        result.assets.push_back(ManifestMountedAsset{plan.assetId, plan.kind, plan.slot,
                                                     plan.typeHash, std::move(vfsPathForResult),
                                                     plan.newlyRegistered});
    }

    // Populate dependency summary.
    result.dependencies.reserve(manifest.dependencies.size());
    for (const auto& dep : manifest.dependencies) {
        result.dependencies.push_back(
            ManifestMountedDependency{dep.fromAssetId, dep.toAssetId, dep.usage});
    }

    return Result<ManifestMountResult>::Ok(std::move(result));
}

} // namespace duct::resource
