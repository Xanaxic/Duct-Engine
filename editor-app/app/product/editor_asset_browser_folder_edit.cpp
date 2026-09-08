#include "editor_asset_browser_folder_edit.h"

#include "engine/core/error/error.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/scene/scene_world.h"
#include "tools/asset_database/asset_database.h"

#include <algorithm>
#include <map>
#include <ranges>
#include <string>

namespace duct::editor {

auto NextNewFolderLabel(std::span<const std::string_view> siblingLabels) -> std::string {
    const auto taken = [&](std::string_view name) {
        return std::ranges::any_of(siblingLabels, [&](std::string_view sibling) {
            return asset_database::ContentNamesCollide(sibling, name);
        });
    };
    if (!taken(kAssetBrowserNewFolderLabel) &&
        asset_database::ValidateContentName(kAssetBrowserNewFolderLabel).IsOk()) {
        return std::string(kAssetBrowserNewFolderLabel);
    }
    for (int ordinal = 2;; ++ordinal) {
        std::string candidate =
            std::string(kAssetBrowserNewFolderLabel) + " (" + std::to_string(ordinal) + ")";
        if (!taken(candidate) && asset_database::ValidateContentName(candidate).IsOk()) {
            return candidate;
        }
    }
}

auto MakeContentFolderStableId(std::string_view parentFolderId, std::string_view name) -> std::string {
    if (parentFolderId == kProjectContentRootId) {
        return std::string(parentFolderId) + std::string(name);
    }
    return std::string(parentFolderId) + "/" + std::string(name);
}

auto ContentRelativeFolderPath(std::string_view folderId) -> Result<std::filesystem::path> {
    if (!folderId.starts_with(kProjectContentRootId)) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidPath,
                                                  "Folder is outside Content",
                                                  ErrorSubsystem::Editor);
    }
    return io::PathFromUtf8(folderId.substr(kProjectContentRootId.size()));
}

auto SiblingFolderLabels(const AssetBrowserCatalog& catalog, std::string_view parentFolderId)
    -> std::vector<std::string_view> {
    std::size_t parentIndex = kAssetBrowserNoFolder;
    const auto& folders = catalog.Folders();
    for (std::size_t index = 0; index < folders.size(); ++index) {
        if (folders[index].stableId == parentFolderId) {
            parentIndex = index;
            break;
        }
    }
    std::vector<std::string_view> labels;
    if (parentIndex == kAssetBrowserNoFolder) {
        return labels;
    }
    for (const auto& folder : folders) {
        if (folder.parentIndex == parentIndex) {
            labels.push_back(folder.label);
        }
    }
    return labels;
}

auto CatalogHasFolder(const AssetBrowserCatalog& catalog, std::string_view folderId) noexcept
    -> bool {
    return std::ranges::any_of(catalog.Folders(),
                               [&](const auto& folder) { return folder.stableId == folderId; });
}

auto FolderLabel(const AssetBrowserCatalog& catalog, std::string_view folderId)
    -> Result<std::string_view> {
    const auto found = std::ranges::find(catalog.Folders(), folderId,
                                         &ProjectContentFolder::stableId);
    if (found == catalog.Folders().end()) {
        return Result<std::string_view>::Err(ErrorCode::FileNotFound,
                                             "Folder is not in the catalog",
                                             ErrorSubsystem::Editor);
    }
    return Result<std::string_view>::Ok(found->label);
}

auto FormatFolderTrashConfirmation(const FolderTrashPreview& preview) -> std::string {
    std::string text = "Delete folder \"" + preview.folderName + "\"?\n";
    text += std::to_string(preview.entries.size());
    text += preview.entries.size() == 1 ? " entry" : " entries";
    std::map<std::string, std::vector<std::string>> byType;
    for (const auto& entry : preview.entries) {
        byType[entry.typeName].push_back(entry.sourcePath);
    }
    for (const auto& [type, paths] : byType) {
        text += "\n\n";
        text += type;
        for (const auto& path : paths) {
            text += "\n  ";
            text += path;
        }
    }
    return text;
}

auto FormatCatalogRefreshFailed(const AssetOperationReceipt& receipt) -> std::string {
    std::string text(kAssetBrowserCatalogRefreshFailed);
    if (!receipt.catalogDiagnostic.empty()) {
        text += ": ";
        text += receipt.catalogDiagnostic;
    }
    return text;
}

auto PrepareFolderTrashConfirmation(ProjectAssets& assets, std::string_view folderId,
                                    const scene::SceneWorld& scene, core::TypeRegistry& types,
                                    const std::filesystem::path& activeSceneSource)
    -> Result<FolderTrashConfirmation> {
    DUCT_TRY_ASSIGN(auto relative, ContentRelativeFolderPath(folderId));
    FolderTrashConfirmation confirmation;
    confirmation.folderId = std::string(folderId);
    confirmation.dialog.canCommit = false;
    confirmation.dialog.refreshOnly = false;
    if (const auto& snapshot = assets.Snapshot(); snapshot)
        confirmation.dialog.sessionEpoch = snapshot->sessionEpoch;
    auto preview = assets.PreviewTrashFolder(relative, scene, types, activeSceneSource);
    if (preview.IsErr()) {
        ApplyAssetOperationFailure(confirmation.dialog, preview.GetError());
        return Result<FolderTrashConfirmation>::Ok(std::move(confirmation));
    }
    confirmation.dialog.phase = AssetPathDialogPhase::Preparing;
    confirmation.dialog.status = std::string(kAssetBrowserPreparingFolderDeletion);
    confirmation.dialog.previewRequestId = preview.Unwrap();
    return Result<FolderTrashConfirmation>::Ok(std::move(confirmation));
}

auto PublishFolderTrashPreview(AssetPathDialogStatus& dialog,
                               const std::optional<FolderTrashPreviewResult>& preview)
    -> bool {
    if (!preview)
        return false;
    if (preview->requestId != dialog.previewRequestId ||
        preview->sessionEpoch != dialog.sessionEpoch)
        return false;
    dialog.status.clear();
    dialog.refreshOnly = false;
    dialog.error = preview->error;
    if (preview->preview) {
        dialog.phase = AssetPathDialogPhase::Ready;
        dialog.listing = FormatFolderTrashConfirmation(*preview->preview);
        dialog.canCommit = true;
    } else {
        dialog.phase = AssetPathDialogPhase::Failed;
        dialog.canCommit = false;
        if (dialog.listing.empty())
            dialog.listing = "Folder deletion is unavailable.";
    }
    return true;
}

void ApplyAssetOperationReceipt(AssetPathDialogStatus& dialog,
                                const AssetOperationReceipt& receipt,
                                std::string_view diagnostic) {
    if (!receipt.terminal || receipt.sessionEpoch != dialog.sessionEpoch ||
        receipt.operationId != dialog.operationId)
        return;
    dialog.status.clear();
    if (receipt.commitState == AssetCommitState::Committed) {
        if (receipt.catalogState == AssetCatalogState::Failed) {
            dialog.phase = AssetPathDialogPhase::CatalogRefreshFailed;
            dialog.error = FormatCatalogRefreshFailed(receipt);
            dialog.canCommit = true;
            dialog.refreshOnly = true;
            return;
        }
        dialog.phase = AssetPathDialogPhase::Completed;
        dialog.error.clear();
        dialog.canCommit = false;
        dialog.refreshOnly = false;
        return;
    }
    dialog.phase = AssetPathDialogPhase::Failed;
    dialog.refreshOnly = false;
    dialog.canCommit = false;
    if (!receipt.writeDiagnostic.empty())
        dialog.error = receipt.writeDiagnostic;
    else if (!diagnostic.empty())
        dialog.error = std::string(diagnostic);
    else
        dialog.error = "Asset operation did not commit.";
}

void ApplyAssetOperationFailure(AssetPathDialogStatus& dialog, const Error& error) {
    dialog.phase = AssetPathDialogPhase::Failed;
    dialog.status.clear();
    dialog.error = FormatError(error);
    dialog.canCommit = false;
    dialog.refreshOnly = false;
}

auto AssetPathDialogBusy(const AssetPathDialogStatus& dialog) noexcept -> bool {
    return dialog.phase == AssetPathDialogPhase::Preparing ||
           dialog.phase == AssetPathDialogPhase::Executing;
}

auto AssetPathDialogPrimaryLabel(AssetBrowserAction action,
                                 const AssetPathDialogStatus& dialog) -> std::string_view {
    if (dialog.refreshOnly)
        return "Refresh";
    if (action == AssetBrowserAction::Trash)
        return "Delete";
    if (action == AssetBrowserAction::Restore)
        return "Restore";
    return "Apply";
}

} // namespace duct::editor
