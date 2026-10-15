#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/project_id.h"
#include "tools/asset_database/project_asset_write_session.h"

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace duct::asset_importer {
struct ProjectAssetMoveRequest {
    std::filesystem::path projectRoot{};
    std::filesystem::path contentRoot{};
    std::filesystem::path sourcePath{};
    std::filesystem::path destinationPath{};
    core::AssetId expectedSourceId{};
    std::filesystem::path projectManifestRelativePath{};
    std::optional<std::filesystem::path> relocatedDefaultScene{};
    std::optional<core::ProjectId> expectedProjectId{};
};

struct ProjectAssetFolderRenameRequest {
    std::filesystem::path projectRoot{};
    std::filesystem::path contentRoot{};
    std::filesystem::path folderPath{};
    std::string newName{};
    asset_database::PrepareBudget prepareBudget{};
    std::filesystem::path projectManifestRelativePath{};
    std::optional<std::filesystem::path> relocatedDefaultScene{};
    std::optional<core::ProjectId> expectedProjectId{};
};

struct ProjectAssetFolderRenameOutcome {
    std::string cleanupDiagnostic{};
    std::size_t unregisteredFileCount = 0;
};

struct ProjectAssetFolderTrashRequest {
    std::filesystem::path projectRoot{};
    std::filesystem::path contentRoot{};
    std::filesystem::path folderPath{};
    asset_database::PrepareBudget prepareBudget{};
};

struct ProjectAssetFolderTrashSource {
    core::AssetId sourceId{};
    std::filesystem::path sourcePath{};
    std::vector<core::AssetId> identities{};
};

struct ProjectAssetFolderTrashPlan {
    std::filesystem::path folder{};
    std::vector<std::filesystem::path> directories{};
    std::vector<ProjectAssetFolderTrashSource> sources{};
};

/// Relocates a source, identity and owned attachments; copies unowned relative inputs.
[[nodiscard]] auto
MoveProjectAsset(const ProjectAssetMoveRequest& request, const std::atomic_bool& cancelled,
                 const std::function<Result<void>(std::span<const std::filesystem::path>)>&
                     validateReferences = {}) -> Result<asset_database::CommitOutcome>;
/// Relocates a Content folder and every source locator in its subtree as one write set.
[[nodiscard]] auto RenameProjectFolder(
    const ProjectAssetFolderRenameRequest& request, const std::atomic_bool& cancelled,
    const std::function<void()>& afterPrepared = {},
    const std::function<void(asset_database::CommitStage, std::size_t)>& observe = {},
    const std::function<void()>& afterParsed = {}) -> Result<ProjectAssetFolderRenameOutcome>;
/// Recursively collects registered sources in a Content folder. Unregistered files fail the plan.
[[nodiscard]] auto CollectProjectFolderTrash(const ProjectAssetFolderTrashRequest& request,
                                             const std::atomic_bool& cancelled)
    -> Result<ProjectAssetFolderTrashPlan>;
/// Archives every registered source in a Content folder to per-AssetId Trash as one write set.
[[nodiscard]] auto TrashProjectFolder(
    const ProjectAssetFolderTrashRequest& request,
    const std::function<Result<void>(std::span<const core::AssetId>,
                                     std::span<const std::filesystem::path>)>& validateReferences,
    const std::atomic_bool& cancelled) -> Result<asset_database::CommitOutcome>;
/// The Editor provides a complete reference check under the project writer lock.
[[nodiscard]] auto TrashProjectAsset(
    const ProjectAssetMoveRequest& request,
    const std::function<Result<void>(std::span<const core::AssetId>,
                                     std::span<const std::filesystem::path>)>& validateReferences,
    const std::atomic_bool& cancelled) -> Result<asset_database::CommitOutcome>;
[[nodiscard]] auto RestoreProjectAsset(const std::filesystem::path& projectRoot,
                                       const std::filesystem::path& contentRoot,
                                       core::AssetId sourceId, const std::atomic_bool& cancelled)
    -> Result<asset_database::CommitOutcome>;
} // namespace duct::asset_importer
