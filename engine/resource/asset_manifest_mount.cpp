#include "engine/resource/asset_manifest.h"

#include "engine/core/error/error_code.h"
#include "engine/resource/internal/asset_manifest_internal.h"
#include "engine/resource/asset_registry.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::resource {

auto RegisterManifestAssets(const AssetManifest& manifest, AssetRegistry& registry,
                            std::string_view virtualRoot) -> Result<std::size_t> {
    auto rootResult = detail::ValidateVirtualRoot(virtualRoot);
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
        auto typeHashResult = ResolveManifestAssetTypeHash(entry.kind, entry.typeName);
        if (typeHashResult.IsErr()) {
            return Result<std::size_t>::Err(typeHashResult.GetError(),
                                            std::string(typeHashResult.GetMessage()));
        }
        std::uint64_t typeHash = std::move(typeHashResult).Unwrap();
        auto vfsPath = detail::JoinVfsPath(virtualRoot, entry.path);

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
    auto rootResult = detail::ValidateVirtualRoot(desc.virtualRoot);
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
        auto typeHashResult = ResolveManifestAssetTypeHash(entry.kind, entry.typeName);
        if (typeHashResult.IsErr()) {
            return Result<ManifestMountResult>::Err(typeHashResult.GetError(),
                                                    std::string(typeHashResult.GetMessage()));
        }
        std::uint64_t typeHash = std::move(typeHashResult).Unwrap();
        auto vfsPath = detail::JoinVfsPath(desc.virtualRoot, entry.path);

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

    result.dependencies.reserve(manifest.dependencies.size());
    for (const auto& dep : manifest.dependencies) {
        result.dependencies.push_back(
            ManifestMountedDependency{dep.fromAssetId, dep.toAssetId, dep.usage});
    }

    return Result<ManifestMountResult>::Ok(std::move(result));
}

} // namespace duct::resource
