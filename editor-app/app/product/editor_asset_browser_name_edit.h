#pragma once

#include "editor-app/app/product/editor_project_assets.h"
#include "editor-app/app/product/projection/editor_asset_browser_projector.h"

#include "engine/core/error/error.h"
#include "engine/core/error/result.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace duct::editor {

inline constexpr std::string_view kAssetBrowserNewFolderLabel = "New Folder";
inline constexpr std::string_view kAssetBrowserCatalogRefreshFailed =
    "operation completed, catalog refresh failed";

enum class AssetBrowserNameEditKind : std::uint8_t {
    CreatedFolder,
    Folder,
    Asset,
};

struct AssetBrowserNameEdit {
    std::string itemId{};
    std::string parentFolderId{};
    std::string previousName{};
    std::string draft{};
    AssetBrowserNameEditKind kind = AssetBrowserNameEditKind::Folder;
    asset_browser::RenamePresentation presentation = asset_browser::RenamePresentation::Content;
    bool awaitingCatalog = false;
    bool focusRequested = false;
    std::uint64_t sessionEpoch = 0;
    std::uint64_t operationId = 0;
};

[[nodiscard]] auto NextNewFolderLabel(std::span<const std::string_view> siblingLabels)
    -> std::string;

[[nodiscard]] auto MakeContentFolderStableId(std::string_view parentFolderId, std::string_view name)
    -> std::string;

[[nodiscard]] auto ContentRelativeFolderPath(std::string_view folderId)
    -> Result<std::filesystem::path>;

[[nodiscard]] auto SiblingFolderLabels(const AssetBrowserCatalog& catalog,
                                       std::string_view parentFolderId)
    -> std::vector<std::string_view>;

[[nodiscard]] auto CatalogHasFolder(const AssetBrowserCatalog& catalog,
                                    std::string_view folderId) noexcept -> bool;

[[nodiscard]] auto FolderLabel(const AssetBrowserCatalog& catalog, std::string_view folderId)
    -> Result<std::string_view>;

struct BeginRenameResult {
    std::optional<AssetBrowserNameEdit> edit{};
    std::string rejection{};
};

/// Begins naming an existing folder or asset. The target kind follows the stable id: content folder
/// ids are folder targets, asset browser keys are asset targets.
[[nodiscard]] auto BeginRename(std::string_view stableId, const AssetBrowserCatalog* catalog,
                               bool scanning, bool editActive) -> BeginRenameResult;

struct BeginNewFolderResult {
    std::optional<AssetBrowserNameEdit> edit{};
    std::string rejection{};
    std::string parentId{};
    bool navigateToParent = false;
};

[[nodiscard]] auto BeginNewFolder(std::string_view requestedParentId,
                                  std::string_view currentFolderId,
                                  const AssetBrowserCatalog* catalog, ProjectAssets& assets,
                                  bool editActive) -> Result<BeginNewFolderResult>;

void ApplyRenameDraft(AssetBrowserNameEdit& edit, std::string draft);

[[nodiscard]] auto CommitRename(std::optional<AssetBrowserNameEdit>& edit, ProjectAssets& assets,
                                std::string& feedback) -> Result<void>;

struct NameEditAfterWrite {
    bool clearEdit = false;
    bool selectFolder = false;
    std::string selectedFolderId{};
    std::optional<std::string> feedback{};
};

[[nodiscard]] auto
PollNameEditAfterWrite(AssetBrowserNameEdit& edit, const ProjectAssetSnapshot* snapshot,
                       const AssetOperationReceipt& receipt, std::string_view diagnostic)
    -> Result<NameEditAfterWrite>;

[[nodiscard]] auto FormatCatalogRefreshFailed(const AssetOperationReceipt& receipt) -> std::string;

} // namespace duct::editor
