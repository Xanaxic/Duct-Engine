#include "engine/resource/asset_registry.h"

#include "engine/core/error/error_code.h"

#include <utility>

namespace duct::resource {

auto AssetRegistry::RegisterAsset(duct::core::AssetId assetId, std::string vfsPath,
                                  std::uint64_t typeHash, duct::core::ArtifactId artifactId)
    -> duct::Result<void> {
    if (assetId.IsNull()) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "AssetId must not be null",
                                       duct::ErrorSubsystem::Asset);
    }
    if (vfsPath.empty()) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidPath, "VFS path must not be empty",
                                       duct::ErrorSubsystem::Asset);
    }
    if (typeHash == 0) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "Type hash must not be zero",
                                       duct::ErrorSubsystem::Asset);
    }
    if (entries_.contains(assetId)) {
        return duct::Result<void>::Err(duct::ErrorCode::AlreadyExists,
                                       "Asset is already registered", duct::ErrorSubsystem::Asset);
    }
    if (pathIndex_.contains(vfsPath)) {
        return duct::Result<void>::Err(duct::ErrorCode::AlreadyExists,
                                       "VFS path is already registered",
                                       duct::ErrorSubsystem::Asset);
    }

    auto [entryIt, inserted] =
        entries_.emplace(assetId, Entry{std::move(vfsPath), typeHash, artifactId});
    if (!inserted) {
        return duct::Result<void>::Err(duct::ErrorCode::AlreadyExists,
                                       "Asset is already registered", duct::ErrorSubsystem::Asset);
    }
    pathIndex_.emplace(entryIt->second.vfsPath, assetId);
    return duct::Result<void>::Ok();
}

auto AssetRegistry::IsRegistered(duct::core::AssetId assetId) const noexcept -> bool {
    return entries_.contains(assetId);
}

auto AssetRegistry::GetPath(duct::core::AssetId assetId) const -> duct::Result<std::string_view> {
    if (assetId.IsNull()) {
        return duct::Result<std::string_view>::Err(
            duct::ErrorCode::InvalidData, "AssetId must not be null", duct::ErrorSubsystem::Asset);
    }
    auto it = entries_.find(assetId);
    if (it == entries_.end()) {
        return duct::Result<std::string_view>::Err(duct::ErrorCode::AssetNotFound,
                                                   "Asset not found in registry",
                                                   duct::ErrorSubsystem::Asset);
    }
    // Returned view is valid as long as the entry is not modified or removed.
    return duct::Result<std::string_view>::Ok(std::string_view(it->second.vfsPath));
}

auto AssetRegistry::GetAssetIdForPath(std::string_view vfsPath) const
    -> duct::Result<duct::core::AssetId> {
    if (vfsPath.empty()) {
        return duct::Result<duct::core::AssetId>::Err(duct::ErrorCode::InvalidPath,
                                                      "VFS path must not be empty",
                                                      duct::ErrorSubsystem::Asset);
    }
    auto it = pathIndex_.find(vfsPath);
    if (it == pathIndex_.end()) {
        return duct::Result<duct::core::AssetId>::Err(duct::ErrorCode::AssetNotFound,
                                                      "Path not found in registry",
                                                      duct::ErrorSubsystem::Asset);
    }
    return duct::Result<duct::core::AssetId>::Ok(it->second);
}

auto AssetRegistry::GetRegisteredTypeHash(duct::core::AssetId assetId) const
    -> duct::Result<std::uint64_t> {
    if (assetId.IsNull()) {
        return duct::Result<std::uint64_t>::Err(
            duct::ErrorCode::InvalidData, "AssetId must not be null", duct::ErrorSubsystem::Asset);
    }
    auto it = entries_.find(assetId);
    if (it == entries_.end()) {
        return duct::Result<std::uint64_t>::Err(duct::ErrorCode::AssetNotFound,
                                                "Asset not found in registry",
                                                duct::ErrorSubsystem::Asset);
    }
    return duct::Result<std::uint64_t>::Ok(it->second.typeHash);
}

auto AssetRegistry::GetRegisteredArtifact(duct::core::AssetId assetId) const
    -> duct::Result<duct::core::ArtifactId> {
    auto it = entries_.find(assetId);
    if (it == entries_.end()) {
        return Result<duct::core::ArtifactId>::Err(
            ErrorCode::AssetNotFound, "Asset not found in registry", ErrorSubsystem::Asset);
    }
    return Result<duct::core::ArtifactId>::Ok(it->second.artifactId);
}

auto AssetRegistry::Unregister(duct::core::AssetId assetId) -> duct::Result<void> {
    if (assetId.IsNull()) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "AssetId must not be null",
                                       duct::ErrorSubsystem::Asset);
    }
    if (!entries_.contains(assetId)) {
        return duct::Result<void>::Err(duct::ErrorCode::AssetNotFound,
                                       "Asset not found in registry", duct::ErrorSubsystem::Asset);
    }
    auto it = entries_.find(assetId);
    pathIndex_.erase(it->second.vfsPath);
    entries_.erase(it);
    return duct::Result<void>::Ok();
}

auto AssetRegistry::GetEntryCount() const noexcept -> std::size_t {
    return entries_.size();
}

} // namespace duct::resource
