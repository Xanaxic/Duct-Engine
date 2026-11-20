#include "engine/resource/asset_manifest.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/internal/asset_manifest_internal.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::resource {

auto RegisterManifestAssets(const AssetManifest& manifest, AssetRegistry& registry,
                            std::string_view virtualRoot, const AssetKindRegistry& kinds)
    -> Result<std::size_t> {
    DUCT_TRY(detail::ValidateVirtualRoot(virtualRoot));

    DUCT_TRY(ValidateAssetManifest(manifest, kinds));

    struct RegistrationPlan {
        duct::core::AssetId assetId{};
        duct::core::ArtifactId artifactId{};
        std::string vfsPath{};
        std::uint64_t typeHash = 0;
        bool shouldRegister = false;
    };

    std::vector<RegistrationPlan> plans;
    plans.reserve(manifest.assets.size());

    // Preflight every entry before mutating the registry so failures leave no partial state.
    for (const auto& entry : manifest.assets) {
        auto typeHashResult = kinds.ResolveTypeHash(entry.kind, entry.typeName);
        if (typeHashResult.IsErr()) {
            return Result<std::size_t>::Err(std::move(typeHashResult).TakeError());
        }
        std::uint64_t typeHash = std::move(typeHashResult).Unwrap();
        auto vfsPath = detail::JoinVfsPath(virtualRoot, entry.path);

        if (registry.IsRegistered(entry.assetId)) {
            auto existingPathResult = registry.GetPath(entry.assetId);
            auto existingHashResult = registry.GetRegisteredTypeHash(entry.assetId);

            if (existingPathResult.IsErr() || existingHashResult.IsErr()) {
                return Result<std::size_t>::Err(
                    ErrorCode::AlreadyExists, "Failed to inspect existing registration for AssetId",
                    duct::ErrorSubsystem::Asset);
            }

            std::string_view existingPath = std::move(existingPathResult).Unwrap();
            std::uint64_t existingHash = std::move(existingHashResult).Unwrap();

            if (existingPath == vfsPath && existingHash == typeHash) {
                plans.push_back(RegistrationPlan{entry.assetId, entry.artifactId,
                                                 std::move(vfsPath), typeHash, false});
                continue;
            }
            return Result<std::size_t>::Err(
                ErrorCode::AlreadyExists,
                "Asset is already registered with different path or type hash",
                duct::ErrorSubsystem::Asset);
        }

        auto existingPathOwnerResult = registry.GetAssetIdForPath(vfsPath);
        if (existingPathOwnerResult.IsOk()) {
            return Result<std::size_t>::Err(
                ErrorCode::AlreadyExists, "VFS path is already registered for a different AssetId",
                duct::ErrorSubsystem::Asset);
        }
        if (existingPathOwnerResult.GetError().Code() != ErrorCode::AssetNotFound) {
            return Result<std::size_t>::Err(std::move(existingPathOwnerResult).TakeError());
        }

        plans.push_back(
            RegistrationPlan{entry.assetId, entry.artifactId, std::move(vfsPath), typeHash, true});
    }

    std::size_t registeredCount = 0;
    for (auto& plan : plans) {
        if (!plan.shouldRegister) {
            continue;
        }
        auto registerResult = registry.RegisterAsset(plan.assetId, std::move(plan.vfsPath),
                                                     plan.typeHash, plan.artifactId);
        if (registerResult.IsErr()) {
            return Result<std::size_t>::Err(std::move(registerResult).TakeError());
        }
        ++registeredCount;
    }

    return Result<std::size_t>::Ok(registeredCount);
}

auto MountAssetManifest(const AssetManifest& manifest, AssetRegistry& registry,
                        const ManifestMountDesc& desc, const AssetKindRegistry& kinds)
    -> Result<ManifestMountResult> {
    return MountAssetManifests({&manifest, 1}, registry, desc, kinds);
}

auto MountAssetManifests(std::span<const AssetManifest> manifests, AssetRegistry& registry,
                         const ManifestMountDesc& desc, const AssetKindRegistry& kinds)
    -> Result<ManifestMountResult> {
    DUCT_TRY(detail::ValidateVirtualRoot(desc.virtualRoot));
    std::vector<const ManifestEntry*> entries;
    std::unordered_set<core::AssetId, core::AssetIdHash> ids;
    std::unordered_set<std::string> paths;
    for (const auto& manifest : manifests) {
        DUCT_TRY(ValidateAssetManifest(manifest, kinds));
        for (const auto& entry : manifest.assets) {
            if (!ids.insert(entry.assetId).second || !paths.insert(entry.path).second)
                return Result<ManifestMountResult>::Err(
                    ErrorCode::InvalidData, "Manifest set contains a duplicate AssetId or path",
                    ErrorSubsystem::Asset);
            entries.push_back(&entry);
        }
    }

    ManifestMountResult result;
    result.rootMeshAssetId = manifests.size() == 1 ? manifests[0].rootMeshAssetId : core::AssetId{};
    result.assets.reserve(entries.size());

    struct PlannedEntry {
        duct::core::AssetId assetId{};
        duct::core::ArtifactId artifactId{};
        std::string vfsPath{};
        std::uint64_t typeHash = 0;
        AssetKindId kind{};
        std::uint32_t slot = 0;
        ManifestMountAction action = ManifestMountAction::AlreadyPresent;
    };

    std::vector<PlannedEntry> planned;
    planned.reserve(entries.size());

    // Preflight every entry before mutating the registry.
    for (const auto* sourceEntry : entries) {
        const auto& entry = *sourceEntry;
        auto typeHashResult = kinds.ResolveTypeHash(entry.kind, entry.typeName);
        if (typeHashResult.IsErr()) {
            return Result<ManifestMountResult>::Err(std::move(typeHashResult).TakeError());
        }
        std::uint64_t typeHash = std::move(typeHashResult).Unwrap();
        auto vfsPath = detail::JoinVfsPath(desc.virtualRoot, entry.path);

        PlannedEntry plan{entry.assetId,
                          entry.artifactId,
                          std::move(vfsPath),
                          typeHash,
                          entry.kind,
                          entry.slot,
                          ManifestMountAction::AlreadyPresent};

        if (registry.IsRegistered(entry.assetId)) {
            auto existingPathResult = registry.GetPath(entry.assetId);
            auto existingHashResult = registry.GetRegisteredTypeHash(entry.assetId);

            if (existingPathResult.IsErr() || existingHashResult.IsErr()) {
                return Result<ManifestMountResult>::Err(
                    ErrorCode::AlreadyExists, "Failed to inspect existing registration for AssetId",
                    duct::ErrorSubsystem::Asset);
            }

            std::string_view existingPath = std::move(existingPathResult).Unwrap();
            std::uint64_t existingHash = std::move(existingHashResult).Unwrap();
            const auto existingArtifact = registry.GetRegisteredArtifact(entry.assetId).Unwrap();

            if (existingPath == plan.vfsPath && existingHash == plan.typeHash &&
                (existingArtifact == plan.artifactId || !desc.rebindChangedPaths)) {
                if (!desc.allowIdempotent) {
                    return Result<ManifestMountResult>::Err(
                        ErrorCode::AlreadyExists,
                        "Asset is already registered and allowIdempotent is false",
                        duct::ErrorSubsystem::Asset);
                }
                plan.action = ManifestMountAction::AlreadyPresent;
            } else if (existingHash != plan.typeHash || !desc.rebindChangedPaths) {
                return Result<ManifestMountResult>::Err(
                    ErrorCode::AlreadyExists,
                    "Asset is already registered with different path or type hash",
                    duct::ErrorSubsystem::Asset);
            } else {
                auto pathOwner = registry.GetAssetIdForPath(plan.vfsPath);
                if (pathOwner.IsOk()) {
                    if (pathOwner.Unwrap() != entry.assetId) {
                        return Result<ManifestMountResult>::Err(
                            ErrorCode::AlreadyExists,
                            "VFS path is already registered for a different AssetId",
                            duct::ErrorSubsystem::Asset);
                    }
                } else if (pathOwner.GetError().Code() != ErrorCode::AssetNotFound) {
                    return Result<ManifestMountResult>::Err(std::move(pathOwner).TakeError());
                }
                plan.action = ManifestMountAction::Rebound;
            }
        } else {
            auto existingPathOwnerResult = registry.GetAssetIdForPath(plan.vfsPath);
            if (existingPathOwnerResult.IsOk()) {
                return Result<ManifestMountResult>::Err(
                    ErrorCode::AlreadyExists,
                    "VFS path is already registered for a different AssetId",
                    duct::ErrorSubsystem::Asset);
            }
            if (existingPathOwnerResult.GetError().Code() != ErrorCode::AssetNotFound) {
                return Result<ManifestMountResult>::Err(
                    std::move(existingPathOwnerResult).TakeError());
            }
            plan.action = ManifestMountAction::Registered;
        }

        planned.push_back(std::move(plan));
    }

    for (const auto& plan : planned) {
        if (plan.action != ManifestMountAction::Rebound) {
            continue;
        }
        auto unregistered = registry.Unregister(plan.assetId);
        if (unregistered.IsErr()) {
            return Result<ManifestMountResult>::Err(std::move(unregistered).TakeError());
        }
    }

    for (auto& plan : planned) {
        auto vfsPathForResult = plan.vfsPath;

        if (plan.action == ManifestMountAction::Registered ||
            plan.action == ManifestMountAction::Rebound) {
            auto registerResult = registry.RegisterAsset(plan.assetId, std::move(plan.vfsPath),
                                                         plan.typeHash, plan.artifactId);
            if (registerResult.IsErr()) {
                return Result<ManifestMountResult>::Err(std::move(registerResult).TakeError());
            }
            if (plan.action == ManifestMountAction::Registered) {
                ++result.registeredCount;
            } else {
                ++result.reboundCount;
            }
        } else {
            ++result.alreadyPresentCount;
        }

        result.assets.push_back(ManifestMountedAsset{plan.assetId, plan.kind, plan.slot,
                                                     plan.typeHash, std::move(vfsPathForResult),
                                                     plan.action});
    }

    for (const auto& manifest : manifests)
        for (const auto& dep : manifest.dependencies)
            result.dependencies.push_back(
                ManifestMountedDependency{dep.fromAssetId, dep.toAssetId, dep.usage});

    return Result<ManifestMountResult>::Ok(std::move(result));
}

} // namespace duct::resource
