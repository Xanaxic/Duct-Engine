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
    if (!taken(kEditorAssetBrowserNewFolderLabel) &&
        asset_database::ValidateContentName(kEditorAssetBrowserNewFolderLabel).IsOk()) {
        return std::string(kEditorAssetBrowserNewFolderLabel);
    }
    for (int ordinal = 2;; ++ordinal) {
        std::string candidate =
            std::string(kEditorAssetBrowserNewFolderLabel) + " (" + std::to_string(ordinal) + ")";
        if (!taken(candidate) && asset_database::ValidateContentName(candidate).IsOk()) {
            return candidate;
        }
    }
}

auto MakeContentFolderStableId(std::string_view parentFolderId, std::string_view name) -> std::string {
    if (parentFolderId == kEditorProjectContentRootId) {
        return std::string(parentFolderId) + std::string(name);
    }
    return std::string(parentFolderId) + "/" + std::string(name);
}

auto ContentRelativeFolderPath(std::string_view folderId) -> Result<std::filesystem::path> {
    if (!folderId.starts_with(kEditorProjectContentRootId)) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidPath,
                                                  "Folder is outside Content",
                                                  ErrorSubsystem::Editor);
    }
    return io::PathFromUtf8(folderId.substr(kEditorProjectContentRootId.size()));
}

auto SiblingFolderLabels(const EditorAssetBrowserCatalog& catalog, std::string_view parentFolderId)
    -> std::vector<std::string_view> {
    std::size_t parentIndex = kEditorAssetBrowserNoFolder;
    const auto& folders = catalog.Folders();
    for (std::size_t index = 0; index < folders.size(); ++index) {
        if (folders[index].stableId == parentFolderId) {
            parentIndex = index;
            break;
        }
    }
    std::vector<std::string_view> labels;
    if (parentIndex == kEditorAssetBrowserNoFolder) {
        return labels;
    }
    for (const auto& folder : folders) {
        if (folder.parentIndex == parentIndex) {
            labels.push_back(folder.label);
        }
    }
    return labels;
}

auto CatalogHasFolder(const EditorAssetBrowserCatalog& catalog, std::string_view folderId) noexcept
    -> bool {
    return std::ranges::any_of(catalog.Folders(),
                               [&](const auto& folder) { return folder.stableId == folderId; });
}

auto FolderLabel(const EditorAssetBrowserCatalog& catalog, std::string_view folderId)
    -> Result<std::string_view> {
    const auto found = std::ranges::find(catalog.Folders(), folderId,
                                         &EditorProjectContentFolder::stableId);
    if (found == catalog.Folders().end()) {
        return Result<std::string_view>::Err(ErrorCode::FileNotFound,
                                             "Folder is not in the catalog",
                                             ErrorSubsystem::Editor);
    }
    return Result<std::string_view>::Ok(found->label);
}

auto FormatFolderTrashConfirmation(const EditorFolderTrashPreview& preview) -> std::string {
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

auto FormatCatalogRefreshFailed(const EditorAssetOperationReceipt& receipt) -> std::string {
    std::string text(kEditorAssetBrowserCatalogRefreshFailed);
    if (!receipt.catalogDiagnostic.empty()) {
        text += ": ";
        text += receipt.catalogDiagnostic;
    }
    return text;
}

auto PrepareFolderTrashConfirmation(EditorProjectAssets& assets, std::string_view folderId,
                                    const scene::SceneWorld& scene, core::TypeRegistry& types,
                                    const std::filesystem::path& activeSceneSource)
    -> Result<EditorFolderTrashConfirmation> {
    DUCT_TRY_ASSIGN(auto relative, ContentRelativeFolderPath(folderId));
    EditorFolderTrashConfirmation confirmation;
    confirmation.folderId = std::string(folderId);
    confirmation.dialog.canCommit = false;
    confirmation.dialog.refreshOnly = false;
    if (const auto& snapshot = assets.Snapshot(); snapshot)
        confirmation.dialog.sessionEpoch = snapshot->sessionEpoch;
    auto preview = assets.PreviewTrashFolder(relative, scene, types, activeSceneSource);
    if (preview.IsErr()) {
        ApplyAssetOperationFailure(confirmation.dialog, preview.GetError());
        return Result<EditorFolderTrashConfirmation>::Ok(std::move(confirmation));
    }
    confirmation.dialog.phase = EditorAssetPathDialogPhase::Preparing;
    confirmation.dialog.status = std::string(kEditorAssetBrowserPreparingFolderDeletion);
    confirmation.dialog.previewRequestId = preview.Unwrap();
    return Result<EditorFolderTrashConfirmation>::Ok(std::move(confirmation));
}

auto PublishFolderTrashPreview(EditorAssetPathDialogStatus& dialog,
                               const std::optional<EditorFolderTrashPreviewResult>& preview)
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
        dialog.phase = EditorAssetPathDialogPhase::Ready;
        dialog.listing = FormatFolderTrashConfirmation(*preview->preview);
        dialog.canCommit = true;
    } else {
        dialog.phase = EditorAssetPathDialogPhase::Failed;
        dialog.canCommit = false;
        if (dialog.listing.empty())
            dialog.listing = "Folder deletion is unavailable.";
    }
    return true;
}

void ApplyAssetOperationReceipt(EditorAssetPathDialogStatus& dialog,
                                const EditorAssetOperationReceipt& receipt,
                                std::string_view diagnostic) {
    if (!receipt.terminal || receipt.sessionEpoch != dialog.sessionEpoch ||
        receipt.operationId != dialog.operationId)
        return;
    dialog.status.clear();
    if (receipt.commitState == EditorAssetCommitState::Committed) {
        if (receipt.catalogState == EditorAssetCatalogState::Failed) {
            dialog.phase = EditorAssetPathDialogPhase::CatalogRefreshFailed;
            dialog.error = FormatCatalogRefreshFailed(receipt);
            dialog.canCommit = true;
            dialog.refreshOnly = true;
            return;
        }
        dialog.phase = EditorAssetPathDialogPhase::Completed;
        dialog.error.clear();
        dialog.canCommit = false;
        dialog.refreshOnly = false;
        return;
    }
    dialog.phase = EditorAssetPathDialogPhase::Failed;
    dialog.refreshOnly = false;
    dialog.canCommit = false;
    if (!receipt.writeDiagnostic.empty())
        dialog.error = receipt.writeDiagnostic;
    else if (!diagnostic.empty())
        dialog.error = std::string(diagnostic);
    else
        dialog.error = "Asset operation did not commit.";
}

void ApplyAssetOperationFailure(EditorAssetPathDialogStatus& dialog, const Error& error) {
    dialog.phase = EditorAssetPathDialogPhase::Failed;
    dialog.status.clear();
    dialog.error = FormatError(error);
    dialog.canCommit = false;
    dialog.refreshOnly = false;
}

auto AssetPathDialogBusy(const EditorAssetPathDialogStatus& dialog) noexcept -> bool {
    return dialog.phase == EditorAssetPathDialogPhase::Preparing ||
           dialog.phase == EditorAssetPathDialogPhase::Executing;
}

auto AssetPathDialogPrimaryLabel(EditorAssetBrowserAction action,
                                 const EditorAssetPathDialogStatus& dialog) -> std::string_view {
    if (dialog.refreshOnly)
        return "Refresh";
    if (action == EditorAssetBrowserAction::Trash)
        return "Delete";
    if (action == EditorAssetBrowserAction::Restore)
        return "Restore";
    return "Apply";
}

} // namespace duct::editor
