#include "editor_asset_browser_name_edit.h"

#include "engine/core/error/error.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"
#include "tools/asset_database/asset_database.h"

#include <algorithm>
#include <cctype>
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

auto MakeContentFolderStableId(std::string_view parentFolderId, std::string_view name)
    -> std::string {
    if (parentFolderId == kProjectContentRootId) {
        return std::string(parentFolderId) + std::string(name);
    }
    return std::string(parentFolderId) + "/" + std::string(name);
}

auto ContentRelativeFolderPath(std::string_view folderId) -> Result<std::filesystem::path> {
    if (!folderId.starts_with(kProjectContentRootId)) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath, "Folder is outside Content", ErrorSubsystem::Editor);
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
    const auto found =
        std::ranges::find(catalog.Folders(), folderId, &ProjectContentFolder::stableId);
    if (found == catalog.Folders().end()) {
        return Result<std::string_view>::Err(
            ErrorCode::FileNotFound, "Folder is not in the catalog", ErrorSubsystem::Editor);
    }
    return Result<std::string_view>::Ok(found->label);
}

namespace {

[[nodiscard]] auto CatalogContainsRelativeFolder(const ProjectAssetSnapshot& snapshot,
                                                 std::string_view folderId) -> Result<bool> {
    DUCT_TRY_ASSIGN(auto relative, ContentRelativeFolderPath(folderId));
    DUCT_TRY_ASSIGN(auto path, io::PathToGenericUtf8(relative));
    return Result<bool>::Ok(std::ranges::find(snapshot.catalog.folders, path) !=
                            snapshot.catalog.folders.end());
}

[[nodiscard]] auto BeginFolderRename(std::string_view folderId, const AssetBrowserCatalog& catalog)
    -> BeginRenameResult {
    const auto folder =
        std::ranges::find(catalog.Folders(), folderId, &ProjectContentFolder::stableId);
    if (folder == catalog.Folders().end()) {
        return {.rejection = "Rename target does not exist"};
    }
    if (folder->parentIndex == asset_browser::kNoFolder) {
        return {.rejection = "Content root cannot be renamed"};
    }
    return {.edit = AssetBrowserNameEdit{
                .itemId = std::string(folderId),
                .parentFolderId = catalog.Folders()[folder->parentIndex].stableId,
                .previousName = std::string(folder->label),
                .draft = std::string(folder->label),
                .kind = AssetBrowserNameEditKind::Folder,
                .focusRequested = true,
            }};
}

[[nodiscard]] auto BeginAssetRename(std::string_view stableId, const AssetBrowserCatalog& catalog)
    -> BeginRenameResult {
    const auto asset =
        std::ranges::find(catalog.Assets(), stableId, &ProjectContentAsset::stableId);
    if (asset == catalog.Assets().end()) {
        return {.rejection = "Rename target does not exist"};
    }
    if (!asset->sourceAvailable || asset->trashed) {
        return {.rejection = "Asset cannot be renamed"};
    }
    if (!asset->parentStableId.empty()) {
        return {.rejection = "Child assets cannot be renamed"};
    }
    return {.edit = AssetBrowserNameEdit{
                .itemId = std::string(stableId),
                .previousName = std::string(asset->label),
                .draft = std::string(asset->label),
                .kind = AssetBrowserNameEditKind::Asset,
                .focusRequested = true,
            }};
}

[[nodiscard]] auto CommitAssetRename(AssetBrowserNameEdit& edit,
                                     const ProjectAssetSnapshot& snapshot, ProjectAssets& assets,
                                     std::string& feedback) -> Result<void> {
    DUCT_TRY_ASSIGN(auto assetId, AssetIdFromBrowserKey(edit.itemId));
    const auto record = std::ranges::find_if(snapshot.catalog.assets, [&](const auto& asset) {
        return asset.assetId && *asset.assetId == assetId;
    });
    if (record == snapshot.catalog.assets.end()) {
        feedback = "Asset rename target does not exist";
        edit.focusRequested = true;
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(auto source, io::PathFromUtf8(record->sourcePath));
    const auto relative =
        (snapshot.catalog.projectRoot / source).lexically_relative(snapshot.catalog.contentRoot);
    if (relative.empty() || relative.is_absolute() ||
        (!relative.parent_path().empty() && *relative.begin() == "..")) {
        feedback = "Asset is outside Content";
        edit.focusRequested = true;
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(auto extension, io::PathToUtf8(relative.extension()));
    std::string filenameText = edit.draft;
    if (!extension.empty() && filenameText.size() >= extension.size()) {
        const auto tail =
            std::string_view(filenameText).substr(filenameText.size() - extension.size());
        const bool sameSuffix = std::ranges::equal(tail, extension, [](char left, char right) {
            return std::tolower(static_cast<unsigned char>(left)) ==
                   std::tolower(static_cast<unsigned char>(right));
        });
        if (sameSuffix) {
            filenameText.resize(filenameText.size() - extension.size());
        }
    }
    DUCT_TRY_ASSIGN(auto filename, io::PathFromUtf8(filenameText + std::string(extension)));
    auto renamed = assets.Move(assetId, relative.parent_path() / filename);
    if (renamed.IsErr()) {
        feedback = FormatError(renamed.GetError());
        edit.focusRequested = true;
        return Result<void>::Ok();
    }
    edit.awaitingCatalog = true;
    edit.sessionEpoch = snapshot.sessionEpoch;
    edit.operationId = assets.OperationReceipt().operationId;
    return Result<void>::Ok();
}

} // namespace

auto BeginRename(std::string_view stableId, const AssetBrowserCatalog* catalog, bool scanning,
                 bool editActive) -> BeginRenameResult {
    if (scanning || editActive) {
        return {.rejection = "Rename requires an idle project"};
    }
    if (catalog == nullptr) {
        return {.rejection = "Rename requires a catalog"};
    }
    if (stableId.starts_with(kProjectContentRootId)) {
        return BeginFolderRename(stableId, *catalog);
    }
    return BeginAssetRename(stableId, *catalog);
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
    std::string parentId =
        requestedParentId.empty() ? std::string(currentFolderId) : std::string(requestedParentId);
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
    result.edit = AssetBrowserNameEdit{
        .itemId = folderId,
        .parentFolderId = std::move(parentId),
        .previousName = label,
        .draft = label,
        .kind = AssetBrowserNameEditKind::CreatedFolder,
        .awaitingCatalog = true,
        .sessionEpoch = snapshot->sessionEpoch,
        .operationId = assets.OperationReceipt().operationId,
    };
    return Result<BeginNewFolderResult>::Ok(std::move(result));
}

void ApplyRenameDraft(AssetBrowserNameEdit& edit, std::string draft) {
    if (!edit.awaitingCatalog)
        edit.draft = std::move(draft);
}

auto CommitRename(std::optional<AssetBrowserNameEdit>& edit, ProjectAssets& assets,
                  std::string& feedback) -> Result<void> {
    if (!edit || edit->awaitingCatalog)
        return Result<void>::Err(ErrorCode::InvalidState, "Rename commit requires an active rename",
                                 ErrorSubsystem::Editor);
    if (assets.IsScanning())
        return Result<void>::Err(ErrorCode::InvalidState, "Rename requires an idle project",
                                 ErrorSubsystem::Editor);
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
        feedback = "Rename requires a catalog";
        edit->focusRequested = true;
        return Result<void>::Ok();
    }
    if (edit->kind == AssetBrowserNameEditKind::Asset) {
        return CommitAssetRename(*edit, *snapshot, assets, feedback);
    }
    DUCT_TRY_ASSIGN(auto relative, ContentRelativeFolderPath(edit->itemId));
    auto renamed = assets.RenameFolder(relative, edit->draft);
    if (renamed.IsErr()) {
        feedback = FormatError(renamed.GetError());
        edit->focusRequested = true;
        return Result<void>::Ok();
    }
    edit->awaitingCatalog = true;
    edit->sessionEpoch = snapshot->sessionEpoch;
    edit->operationId = assets.OperationReceipt().operationId;
    return Result<void>::Ok();
}

auto PollNameEditAfterWrite(AssetBrowserNameEdit& edit, const ProjectAssetSnapshot* snapshot,
                            const AssetOperationReceipt& receipt, std::string_view diagnostic)
    -> Result<NameEditAfterWrite> {
    if (snapshot == nullptr || snapshot->sessionEpoch != edit.sessionEpoch) {
        return Result<NameEditAfterWrite>::Ok(
            {.clearEdit = true, .feedback = "Asset project session changed"});
    }
    if (receipt.terminal && receipt.operationId == edit.operationId &&
        receipt.commitState == AssetCommitState::Committed) {
        if (receipt.catalogState == AssetCatalogState::Failed) {
            return Result<NameEditAfterWrite>::Ok(
                {.clearEdit = true, .feedback = FormatCatalogRefreshFailed(receipt)});
        }
        if (edit.kind == AssetBrowserNameEditKind::CreatedFolder) {
            DUCT_TRY_ASSIGN(const bool found,
                            CatalogContainsRelativeFolder(*snapshot, edit.itemId));
            if (found) {
                edit.awaitingCatalog = false;
                edit.focusRequested = true;
                return Result<NameEditAfterWrite>::Ok(
                    {.selectFolder = true, .selectedFolderId = edit.itemId});
            }
            return Result<NameEditAfterWrite>::Ok(
                {.clearEdit = true, .feedback = std::string(diagnostic)});
        }
        if (edit.kind == AssetBrowserNameEditKind::Asset) {
            return Result<NameEditAfterWrite>::Ok({.clearEdit = true});
        }
        NameEditAfterWrite result{.clearEdit = true};
        const auto nextId = MakeContentFolderStableId(edit.parentFolderId, edit.draft);
        DUCT_TRY_ASSIGN(const bool found, CatalogContainsRelativeFolder(*snapshot, nextId));
        if (found) {
            result.selectFolder = true;
            result.selectedFolderId = nextId;
        }
        return Result<NameEditAfterWrite>::Ok(std::move(result));
    }
    if (edit.kind == AssetBrowserNameEditKind::CreatedFolder) {
        return Result<NameEditAfterWrite>::Ok(
            {.clearEdit = true, .feedback = std::string(diagnostic)});
    }
    edit.awaitingCatalog = false;
    edit.focusRequested = true;
    return Result<NameEditAfterWrite>::Ok({.feedback = std::string(diagnostic)});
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
