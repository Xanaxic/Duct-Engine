#include "editor-app/app/product/editor_asset_browser_path_form.h"

#include "engine/core/io/path_codec.h"

#include "engine/core/error/error.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/scene/scene_world.h"

#include <map>
#include <string>
#include <vector>

namespace duct::editor {

auto ContentRelativeFolderPath(std::string_view folderId) -> Result<std::filesystem::path> {
    if (!folderId.starts_with(kProjectContentRootId)) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath, "Folder is outside Content", ErrorSubsystem::Editor);
    }
    return io::PathFromUtf8(folderId.substr(kProjectContentRootId.size()));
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

auto PrepareFolderTrashConfirmation(ProjectAssets& assets, std::string_view folderId,
                                    const scene::World& scene, core::TypeRegistry& types,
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
                               const std::optional<FolderTrashPreviewResult>& preview) -> bool {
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

void ApplyAssetOperationReceipt(AssetPathDialogStatus& dialog, const AssetOperationReceipt& receipt,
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
    DUCT_LOG_ERROR_OBJECT(log::Category{"EditorAssetBrowser"}, error);
    dialog.error = std::string(error.Message());
    dialog.canCommit = false;
    dialog.refreshOnly = false;
}

auto AssetPathDialogBusy(const AssetPathDialogStatus& dialog) noexcept -> bool {
    return dialog.phase == AssetPathDialogPhase::Preparing ||
           dialog.phase == AssetPathDialogPhase::Executing;
}

auto AssetPathDialogPrimaryLabel(asset_browser::Action action, const AssetPathDialogStatus& dialog)
    -> std::string_view {
    if (dialog.refreshOnly)
        return "Refresh";
    if (action == asset_browser::Action::Trash)
        return "Delete";
    if (action == asset_browser::Action::Restore)
        return "Restore";
    return "Apply";
}

auto FormatCatalogRefreshFailed(const AssetOperationReceipt& receipt) -> std::string {
    std::string text(kAssetBrowserCatalogRefreshFailed);
    if (!receipt.catalogDiagnostic.empty()) {
        text += ": ";
        text += receipt.catalogDiagnostic;
    }
    return text;
}

} // namespace duct::editor
