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
    std::size_t parentIndex = asset_browser::kNoFolder;
    const auto& folders = catalog.Folders();
    for (std::size_t index = 0; index < folders.size(); ++index) {
        if (folders[index].stableId == parentFolderId) {
            parentIndex = index;
            break;
        }
    }
    std::vector<std::string_view> labels;
    if (parentIndex == asset_browser::kNoFolder) {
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

namespace {

[[nodiscard]] auto InvalidFolderEditState(std::string message) -> Result<void> {
    return Result<void>::Err(ErrorCode::InvalidState, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto CatalogContainsRelativeFolder(const ProjectAssetSnapshot& snapshot,
                                                 std::string_view folderId) -> Result<bool> {
    DUCT_TRY_ASSIGN(auto relative, ContentRelativeFolderPath(folderId));
    DUCT_TRY_ASSIGN(auto path, io::PathToGenericUtf8(relative));
    return Result<bool>::Ok(std::ranges::find(snapshot.catalog.folders, path) !=
                            snapshot.catalog.folders.end());
}

} // namespace

auto BeginExistingFolderRename(std::string_view folderId, const AssetBrowserCatalog* catalog,
                               bool scanning, bool editActive) -> BeginExistingFolderRenameResult {
    if (scanning || editActive)
        return {.rejection = "Folder rename requires an idle project"};
    if (catalog == nullptr)
        return {.rejection = "Folder rename requires a catalog"};
    if (!CatalogHasFolder(*catalog, folderId))
        return {.rejection = "Folder rename target does not exist"};
    const auto folder =
        std::ranges::find(catalog->Folders(), folderId, &ProjectContentFolder::stableId);
    if (folder->parentIndex == asset_browser::kNoFolder)
        return {.rejection = "Content root cannot be renamed"};
    return {.edit = AssetBrowserFolderEdit{
                .folderId = std::string(folderId),
                .parentFolderId = catalog->Folders()[folder->parentIndex].stableId,
                .previousName = std::string(folder->label),
                .draft = std::string(folder->label),
                .kind = AssetBrowserFolderEditKind::Existing,
                .focusRequested = true,
            }};
}

auto BeginNewFolder(std::string_view requestedParentId, std::string_view currentFolderId,
                    const AssetBrowserCatalog* catalog, ProjectAssets& assets, bool editActive)
    -> Result<BeginNewFolderResult> {
    if (assets.IsScanning() || editActive) {
        return Result<BeginNewFolderResult>::Ok(
            {.rejection = "Folder creation requires an idle project"});
    }
    if (catalog == nullptr) {
        return Result<BeginNewFolderResult>::Ok(
            {.rejection = "Folder creation requires a catalog"});
    }
    std::string parentId = requestedParentId.empty() ? std::string(currentFolderId)
                                                     : std::string(requestedParentId);
    if (!catalog->Folders().empty() && !CatalogHasFolder(*catalog, parentId)) {
        return Result<BeginNewFolderResult>::Ok(
            {.rejection = "Folder creation target does not exist"});
    }
    BeginNewFolderResult result;
    result.parentId = parentId;
    result.navigateToParent = parentId != currentFolderId;
    const auto siblings = SiblingFolderLabels(*catalog, parentId);
    const auto label = NextNewFolderLabel(siblings);
    const auto folderId = MakeContentFolderStableId(parentId, label);
    DUCT_TRY_ASSIGN(auto relative, ContentRelativeFolderPath(folderId));
    const auto& snapshot = assets.Snapshot();
    if (!snapshot) {
        result.rejection = "Folder creation requires a catalog";
        return Result<BeginNewFolderResult>::Ok(std::move(result));
    }
    auto created = assets.CreateFolder(relative);
    if (created.IsErr()) {
        result.rejection = FormatError(created.GetError());
        return Result<BeginNewFolderResult>::Ok(std::move(result));
    }
    result.edit = AssetBrowserFolderEdit{
        .folderId = folderId,
        .parentFolderId = std::move(parentId),
        .previousName = label,
        .draft = label,
        .kind = AssetBrowserFolderEditKind::Created,
        .awaitingCatalog = true,
        .sessionEpoch = snapshot->sessionEpoch,
        .operationId = assets.OperationReceipt().operationId,
    };
    return Result<BeginNewFolderResult>::Ok(std::move(result));
}

void ApplyFolderRenameDraft(AssetBrowserFolderEdit& edit, std::string draft) {
    if (!edit.awaitingCatalog)
        edit.draft = std::move(draft);
}

auto CommitFolderRename(std::optional<AssetBrowserFolderEdit>& edit, ProjectAssets& assets,
                        std::string& feedback) -> Result<void> {
    if (!edit || edit->awaitingCatalog)
        return InvalidFolderEditState("Folder rename commit requires an active folder rename");
    if (assets.IsScanning())
        return InvalidFolderEditState("Folder rename requires an idle project");
    if (edit->draft == edit->previousName) {
        edit.reset();
        return Result<void>::Ok();
    }
    if (auto name = asset_database::ValidateContentName(edit->draft); name.IsErr()) {
        feedback = FormatError(name.GetError());
        edit->focusRequested = true;
        return Result<void>::Ok();
    }
    const auto& snapshot = assets.Snapshot();
    if (!snapshot) {
        feedback = "Folder rename requires a catalog";
        edit->focusRequested = true;
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(auto relative, ContentRelativeFolderPath(edit->folderId));
    auto renamed = assets.RenameFolder(relative, edit->draft);
    if (renamed.IsErr()) {
        feedback = FormatError(renamed.GetError());
        edit->focusRequested = true;
        return Result<void>::Ok();
    }
    edit->kind = AssetBrowserFolderEditKind::Existing;
    edit->awaitingCatalog = true;
    edit->sessionEpoch = snapshot->sessionEpoch;
    edit->operationId = assets.OperationReceipt().operationId;
    return Result<void>::Ok();
}

auto PollFolderEditAfterWrite(AssetBrowserFolderEdit& edit, const ProjectAssetSnapshot* snapshot,
                              const AssetOperationReceipt& receipt, std::string_view diagnostic)
    -> Result<FolderEditAfterWrite> {
    if (snapshot == nullptr || snapshot->sessionEpoch != edit.sessionEpoch) {
        return Result<FolderEditAfterWrite>::Ok(
            {.clearEdit = true, .feedback = "Asset project session changed"});
    }
    if (receipt.terminal && receipt.operationId == edit.operationId &&
        receipt.commitState == AssetCommitState::Committed) {
        if (receipt.catalogState == AssetCatalogState::Failed) {
            return Result<FolderEditAfterWrite>::Ok(
                {.clearEdit = true, .feedback = FormatCatalogRefreshFailed(receipt)});
        }
        if (edit.kind == AssetBrowserFolderEditKind::Created) {
            DUCT_TRY_ASSIGN(const bool found,
                            CatalogContainsRelativeFolder(*snapshot, edit.folderId));
            if (found) {
                edit.awaitingCatalog = false;
                edit.focusRequested = true;
                return Result<FolderEditAfterWrite>::Ok(
                    {.selectFolder = true, .selectedFolderId = edit.folderId});
            }
            return Result<FolderEditAfterWrite>::Ok(
                {.clearEdit = true, .feedback = std::string(diagnostic)});
        }
        FolderEditAfterWrite result{.clearEdit = true};
        const auto nextId = MakeContentFolderStableId(edit.parentFolderId, edit.draft);
        DUCT_TRY_ASSIGN(const bool found, CatalogContainsRelativeFolder(*snapshot, nextId));
        if (found) {
            result.selectFolder = true;
            result.selectedFolderId = nextId;
        }
        return Result<FolderEditAfterWrite>::Ok(std::move(result));
    }
    if (edit.kind == AssetBrowserFolderEditKind::Created) {
        return Result<FolderEditAfterWrite>::Ok(
            {.clearEdit = true, .feedback = std::string(diagnostic)});
    }
    edit.awaitingCatalog = false;
    edit.focusRequested = true;
    return Result<FolderEditAfterWrite>::Ok({.feedback = std::string(diagnostic)});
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

} // namespace duct::editor
