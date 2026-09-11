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

namespace duct::core {
class TypeRegistry;
}
namespace duct::scene {
class World;
}

namespace duct::editor {

inline constexpr std::string_view kAssetBrowserNewFolderLabel = "New Folder";
inline constexpr std::string_view kAssetBrowserPreparingFolderDeletion =
    "Preparing folder deletion...";
inline constexpr std::string_view kAssetBrowserApplyingAssetOperation =
    "Applying asset operation...";
inline constexpr std::string_view kAssetBrowserCatalogRefreshFailed =
    "operation completed, catalog refresh failed";

enum class AssetBrowserFolderEditKind : std::uint8_t {
    Created,
    Existing,
};

struct AssetBrowserFolderEdit {
    std::string folderId{};
    std::string parentFolderId{};
    std::string previousName{};
    std::string draft{};
    AssetBrowserFolderEditKind kind = AssetBrowserFolderEditKind::Created;
    bool awaitingCatalog = false;
    bool focusRequested = false;
    std::uint64_t sessionEpoch = 0;
    std::uint64_t operationId = 0;
};

[[nodiscard]] auto NextNewFolderLabel(std::span<const std::string_view> siblingLabels) -> std::string;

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

struct BeginExistingFolderRenameResult {
    std::optional<AssetBrowserFolderEdit> edit{};
    std::string rejection{};
};

[[nodiscard]] auto BeginExistingFolderRename(std::string_view folderId,
                                             const AssetBrowserCatalog* catalog, bool scanning,
                                             bool editActive) -> BeginExistingFolderRenameResult;

struct BeginNewFolderResult {
    std::optional<AssetBrowserFolderEdit> edit{};
    std::string rejection{};
    std::string parentId{};
    bool navigateToParent = false;
};

[[nodiscard]] auto BeginNewFolder(std::string_view requestedParentId,
                                  std::string_view currentFolderId,
                                  const AssetBrowserCatalog* catalog, ProjectAssets& assets,
                                  bool editActive) -> Result<BeginNewFolderResult>;

void ApplyFolderRenameDraft(AssetBrowserFolderEdit& edit, std::string draft);

[[nodiscard]] auto CommitFolderRename(std::optional<AssetBrowserFolderEdit>& edit,
                                      ProjectAssets& assets, std::string& feedback)
    -> Result<void>;

struct FolderEditAfterWrite {
    bool clearEdit = false;
    bool selectFolder = false;
    std::string selectedFolderId{};
    std::optional<std::string> feedback{};
};

[[nodiscard]] auto PollFolderEditAfterWrite(AssetBrowserFolderEdit& edit,
                                            const ProjectAssetSnapshot* snapshot,
                                            const AssetOperationReceipt& receipt,
                                            std::string_view diagnostic)
    -> Result<FolderEditAfterWrite>;

enum class AssetPathDialogPhase : std::uint8_t {
    Ready,
    Preparing,
    Executing,
    Failed,
    CatalogRefreshFailed,
    Completed,
};

struct AssetPathDialogStatus {
    AssetPathDialogPhase phase = AssetPathDialogPhase::Ready;
    std::string listing{};
    std::string error{};
    std::string status{};
    bool canCommit = true;
    bool refreshOnly = false;
    std::uint64_t sessionEpoch = 0;
    std::uint64_t operationId = 0;
    std::uint64_t previewRequestId = 0;
};

struct FolderTrashConfirmation {
    std::string folderId{};
    AssetPathDialogStatus dialog{};
};

[[nodiscard]] auto FormatFolderTrashConfirmation(const FolderTrashPreview& preview)
    -> std::string;

[[nodiscard]] auto FormatCatalogRefreshFailed(const AssetOperationReceipt& receipt)
    -> std::string;

[[nodiscard]] auto PrepareFolderTrashConfirmation(ProjectAssets& assets, std::string_view folderId,
                                                  const scene::World& scene,
                                                  core::TypeRegistry& types,
                                                  const std::filesystem::path& activeSceneSource)
    -> Result<FolderTrashConfirmation>;

[[nodiscard]] auto PublishFolderTrashPreview(
    AssetPathDialogStatus& dialog,
    const std::optional<FolderTrashPreviewResult>& preview) -> bool;

void ApplyAssetOperationReceipt(AssetPathDialogStatus& dialog,
                                const AssetOperationReceipt& receipt,
                                std::string_view diagnostic);

void ApplyAssetOperationFailure(AssetPathDialogStatus& dialog, const Error& error);

[[nodiscard]] auto AssetPathDialogBusy(const AssetPathDialogStatus& dialog) noexcept -> bool;

[[nodiscard]] auto AssetPathDialogPrimaryLabel(asset_browser::Action action,
                                               const AssetPathDialogStatus& dialog)
    -> std::string_view;

} // namespace duct::editor
