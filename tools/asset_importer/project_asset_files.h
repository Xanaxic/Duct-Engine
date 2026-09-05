#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/asset_id.h"
#include "tools/asset_database/project_asset_write_session.h"

#include <atomic>
#include <filesystem>
#include <functional>

namespace duct::asset_importer {
struct ProjectAssetMoveRequest {
    std::filesystem::path projectRoot;
    std::filesystem::path contentRoot;
    std::filesystem::path sourcePath;
    std::filesystem::path destinationPath;
    core::AssetId expectedSourceId;
};

/// Relocates a source and identity, preserving artifacts and copying required relative inputs.
[[nodiscard]] auto MoveProjectAsset(const ProjectAssetMoveRequest& request,
                                    const std::atomic_bool& cancelled)
    -> Result<asset_database::ProjectAssetCommitOutcome>;
/// The Editor provides a complete reference check under the project writer lock.
[[nodiscard]] auto TrashProjectAsset(
    const ProjectAssetMoveRequest& request,
    const std::function<Result<void>(std::span<const core::AssetId>)>& validateReferences,
    const std::atomic_bool& cancelled) -> Result<asset_database::ProjectAssetCommitOutcome>;
[[nodiscard]] auto RestoreProjectAsset(const std::filesystem::path& projectRoot,
                                       const std::filesystem::path& contentRoot,
                                       core::AssetId sourceId, const std::atomic_bool& cancelled)
    -> Result<asset_database::ProjectAssetCommitOutcome>;
} // namespace duct::asset_importer
