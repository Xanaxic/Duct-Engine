#include "editor_asset_browser_session.h"
#include "editor-app/app/product/editor_project_assets.h"
#include "engine/resource/resource_types/irradiance_volume_resource.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/log/log.h"
#include "engine/ui/editor_framework/editor_builtin_actions.h"

#include "tools/asset_database/asset_database.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <ranges>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace duct::editor {

namespace {

constexpr std::string_view kAssetBrowserNewFolderLabel = "New Folder";

auto MakeContentFolderStableId(std::string_view parentFolderId, std::string_view name)
    -> std::string {
    if (parentFolderId == kProjectContentRootId) {
        return std::string(parentFolderId) + std::string(name);
    }
    return std::string(parentFolderId) + "/" + std::string(name);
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

[[nodiscard]] auto CatalogContainsRelativeFolder(const ProjectAssetSnapshot& snapshot,
                                                 std::string_view folderId) -> Result<bool> {
    DUCT_TRY_ASSIGN(auto relative, ContentRelativeFolderPath(folderId));
    DUCT_TRY_ASSIGN(auto path, io::PathToGenericUtf8(relative));
    return Result<bool>::Ok(std::ranges::find(snapshot.catalog.folders, path) !=
                            snapshot.catalog.folders.end());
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

[[nodiscard]] auto IsValidFilter(asset_browser::Filter value) noexcept -> bool {
    return static_cast<std::uint8_t>(value) <=
           static_cast<std::uint8_t>(asset_browser::Filter::Texture);
}
[[nodiscard]] auto IsValidSort(asset_browser::Sort value) noexcept -> bool {
    return static_cast<std::uint8_t>(value) <= static_cast<std::uint8_t>(asset_browser::Sort::Type);
}
[[nodiscard]] auto IsValidView(asset_browser::ViewMode value) noexcept -> bool {
    return static_cast<std::uint8_t>(value) <=
           static_cast<std::uint8_t>(asset_browser::ViewMode::List);
}
[[nodiscard]] auto IsValidThumbnail(asset_browser::ThumbnailSize value) noexcept -> bool {
    return static_cast<std::uint8_t>(value) <=
           static_cast<std::uint8_t>(asset_browser::ThumbnailSize::Large);
}

void RevealFolder(AssetBrowserProductState& state, std::string folderId) {
    if (folderId == state.currentFolderId) {
        return;
    }
    state.history.resize(state.historyIndex + 1);
    state.history.push_back(std::move(folderId));
    ++state.historyIndex;
    state.currentFolderId = state.history.back();
    state.surface.contentScroll = 0.0F;
    state.surface.contextMenu = {};
}

void Navigate(AssetBrowserProductState& state, std::string stableId) {
    RevealFolder(state, std::move(stableId));
    state.selectedAssetId.clear();
    state.selectedFolderId = state.currentFolderId;
}

[[nodiscard]] auto ActionEnabled(asset_browser::Action action,
                                 asset_browser::Capabilities capabilities) noexcept -> bool {
    switch (action) {
    case asset_browser::Action::Refresh:
        return capabilities.refresh;
    case asset_browser::Action::Reimport:
        return capabilities.reimport;
    case asset_browser::Action::Import:
        return capabilities.importAssets;
    case asset_browser::Action::Trash:
        return capabilities.trashAssets;
    case asset_browser::Action::Restore:
        return capabilities.restoreAssets;
    case asset_browser::Action::Rename:
        return capabilities.beginRename;
    case asset_browser::Action::Move:
        return capabilities.moveAssets;
    case asset_browser::Action::NewFolder:
        return capabilities.createFolder;
    }
    return false;
}

} // namespace

auto AssetBrowserSession::Locate(AssetBrowserProductState& state,
                                 const AssetBrowserCatalog& catalog, core::AssetId asset)
    -> Result<void> {
    const auto id = std::string(kAssetBrowserAssetKeyPrefix) + core::FormatGuid(asset);
    const auto found = std::ranges::find(catalog.Assets(), id, &ProjectContentAsset::stableId);
    if (asset.IsNull() || found == catalog.Assets().end() || !found->sourceAvailable ||
        found->trashed)
        return Result<void>::Err(ErrorCode::AssetNotFound, "Cannot locate the Inspector asset",
                                 ErrorSubsystem::Editor);
    state.filter = asset_browser::Filter::All;
    state.search.clear();
    RevealFolder(state, found->parentFolderId);
    state.selectedAssetId = found->stableId;
    state.selectedFolderId.clear();
    state.surface.revealSelection = true;
    for (auto folder = std::ranges::find(catalog.Folders(), state.currentFolderId,
                                         &ProjectContentFolder::stableId);
         folder != catalog.Folders().end();) {
        state.collapsedFolderIds.erase(folder->stableId);
        if (folder->parentIndex == asset_browser::kNoFolder)
            break;
        folder = catalog.Folders().begin() + folder->parentIndex;
    }
    return Result<void>::Ok();
}

auto AssetBrowserSession::Apply(AssetBrowserProductState& state,
                                const AssetBrowserProjection& projection,
                                std::span<const asset_browser::Intent> intents,
                                asset_browser::Capabilities capabilities,
                                const AssetBrowserServices& services) -> Result<void> {
    AssetBrowserProductState next = state;
    auto* projectAssets = services.assets;
    auto* dialogOwner = services.dialogOwner;
    bool refreshRequested = false;
    bool importRequested = false;
    bool reimportRequested = false;
    // Validate the whole input batch before starting external work. Keep the original typed
    // intents, rather than translating them into a second command protocol.
    std::vector<const asset_browser::Intent*> actions;
    for (const auto& intent : intents) {
        auto applied = std::visit(
            [&](const auto& typed) -> Result<void> {
                using T = std::decay_t<decltype(typed)>;
                if constexpr (std::is_same_v<T, asset_browser::NavigateBackIntent>) {
                    if (next.historyIndex == 0) {
                        return Result<void>::Err(ErrorCode::InvalidState,
                                                 "Asset Browser cannot navigate back",
                                                 ErrorSubsystem::Editor);
                    }
                    --next.historyIndex;
                    next.currentFolderId = next.history[next.historyIndex];
                    next.selectedAssetId.clear();
                    next.selectedFolderId = next.currentFolderId;
                    next.surface.contentScroll = 0.0F;
                    next.surface.contextMenu = {};
                    return Result<void>::Ok();
                } else if constexpr (std::is_same_v<T, asset_browser::NavigateForwardIntent>) {
                    if (next.historyIndex + 1 >= next.history.size()) {
                        return Result<void>::Err(ErrorCode::InvalidState,
                                                 "Asset Browser cannot navigate forward",
                                                 ErrorSubsystem::Editor);
                    }
                    ++next.historyIndex;
                    next.currentFolderId = next.history[next.historyIndex];
                    next.selectedAssetId.clear();
                    next.selectedFolderId = next.currentFolderId;
                    next.surface.contentScroll = 0.0F;
                    next.surface.contextMenu = {};
                    return Result<void>::Ok();
                } else if constexpr (std::is_same_v<T, asset_browser::NavigateFolderIntent>) {
                    if (!projection.HasFolder(typed.stableId)) {
                        return Result<void>::Err(ErrorCode::FileNotFound,
                                                 "Asset Browser target folder does not exist",
                                                 ErrorSubsystem::Editor);
                    }
                    Navigate(next, typed.stableId);
                    return Result<void>::Ok();
                } else if constexpr (std::is_same_v<T, asset_browser::SetSearchIntent>) {
                    next.search = typed.search;
                    next.surface.contentScroll = 0.0F;
                    return Result<void>::Ok();
                } else if constexpr (std::is_same_v<T, asset_browser::SetFilterIntent>) {
                    if (!IsValidFilter(typed.filter)) {
                        return Result<void>::Err(ErrorCode::InvalidData,
                                                 "Asset Browser filter is invalid",
                                                 ErrorSubsystem::Editor);
                    }
                    next.filter = typed.filter;
                    next.surface.contentScroll = 0.0F;
                    return Result<void>::Ok();
                } else if constexpr (std::is_same_v<T, asset_browser::SetSortIntent>) {
                    if (!IsValidSort(typed.sort)) {
                        return Result<void>::Err(ErrorCode::InvalidData,
                                                 "Asset Browser sort is invalid",
                                                 ErrorSubsystem::Editor);
                    }
                    next.sort = typed.sort;
                    return Result<void>::Ok();
                } else if constexpr (std::is_same_v<T, asset_browser::SetViewModeIntent>) {
                    if (!IsValidView(typed.viewMode)) {
                        return Result<void>::Err(ErrorCode::InvalidData,
                                                 "Asset Browser view is invalid",
                                                 ErrorSubsystem::Editor);
                    }
                    next.viewMode = typed.viewMode;
                    next.surface.contentScroll = 0.0F;
                    return Result<void>::Ok();
                } else if constexpr (std::is_same_v<T, asset_browser::SetThumbnailSizeIntent>) {
                    if (!IsValidThumbnail(typed.thumbnailSize)) {
                        return Result<void>::Err(ErrorCode::InvalidData,
                                                 "Asset Browser thumbnail size is invalid",
                                                 ErrorSubsystem::Editor);
                    }
                    next.thumbnailSize = typed.thumbnailSize;
                    return Result<void>::Ok();
                } else if constexpr (std::is_same_v<T, asset_browser::SetSourcesOpenIntent>) {
                    next.surface.sourcesOpen = typed.open;
                    return Result<void>::Ok();
                } else if constexpr (std::is_same_v<T, asset_browser::SetFolderExpandedIntent>) {
                    DUCT_TRY_ASSIGN(const bool expandable,
                                    projection.FolderExpandable(typed.stableId));
                    if (!expandable) {
                        return Result<void>::Err(ErrorCode::InvalidState,
                                                 "Asset Browser leaf folder cannot expand",
                                                 ErrorSubsystem::Editor);
                    }
                    if (typed.expanded) {
                        next.collapsedFolderIds.erase(typed.stableId);
                    } else {
                        next.collapsedFolderIds.insert(typed.stableId);
                    }
                    return Result<void>::Ok();
                } else if constexpr (std::is_same_v<T, asset_browser::SetAssetExpandedIntent>) {
                    if (!typed.stableId.empty() && !projection.HasAsset(typed.stableId)) {
                        return Result<void>::Err(ErrorCode::AssetNotFound,
                                                 "Asset Browser expand target does not exist",
                                                 ErrorSubsystem::Editor);
                    }
                    if (typed.expanded) {
                        next.expandedAssetIds.insert(typed.stableId);
                    } else {
                        next.expandedAssetIds.erase(typed.stableId);
                    }
                    return Result<void>::Ok();
                } else if constexpr (std::is_same_v<T, asset_browser::SelectAssetIntent>) {
                    if (!typed.stableId.empty() && !projection.HasAsset(typed.stableId)) {
                        return Result<void>::Err(ErrorCode::AssetNotFound,
                                                 "Asset Browser selection does not exist",
                                                 ErrorSubsystem::Editor);
                    }
                    if (!typed.stableId.empty()) {
                        if (const auto* asset =
                                asset_browser::FindAsset(projection.Model(), typed.stableId);
                            asset != nullptr &&
                            asset_browser::AssetFolderNeedsReveal(
                                asset->parentFolderId, next.currentFolderId,
                                next.filter == asset_browser::Filter::All && next.search.empty())) {
                            RevealFolder(next, std::string(asset->parentFolderId));
                        }
                    }
                    next.selectedAssetId = typed.stableId;
                    next.selectedFolderId.clear();
                    return Result<void>::Ok();
                } else if constexpr (std::is_same_v<T, asset_browser::SelectFolderIntent>) {
                    if (!projection.HasFolder(typed.stableId)) {
                        return Result<void>::Err(ErrorCode::FileNotFound,
                                                 "Asset Browser folder selection does not exist",
                                                 ErrorSubsystem::Editor);
                    }
                    next.selectedFolderId = typed.stableId;
                    next.selectedAssetId.clear();
                    return Result<void>::Ok();
                } else if constexpr (std::is_same_v<T, asset_browser::NewFolderIntent>) {
                    if (!ActionEnabled(asset_browser::Action::NewFolder, capabilities)) {
                        return Result<void>::Err(ErrorCode::InvalidState,
                                                 "Requested Asset Browser action is unavailable",
                                                 ErrorSubsystem::Editor);
                    }
                    actions.push_back(&intent);
                    return Result<void>::Ok();
                } else if constexpr (std::is_same_v<T, asset_browser::BeginRenameIntent>) {
                    if (!capabilities.beginRename) {
                        return Result<void>::Err(ErrorCode::InvalidState,
                                                 "Requested Asset Browser action is unavailable",
                                                 ErrorSubsystem::Editor);
                    }
                    actions.push_back(&intent);
                    return Result<void>::Ok();
                } else if constexpr (std::is_same_v<T, asset_browser::SetRenameDraftIntent>) {
                    actions.push_back(&intent);
                    return Result<void>::Ok();
                } else if constexpr (std::is_same_v<T, asset_browser::CommitRenameIntent>) {
                    if (projectAssets != nullptr && projectAssets->IsScanning()) {
                        return Result<void>::Err(ErrorCode::InvalidState,
                                                 "Rename requires an idle project",
                                                 ErrorSubsystem::Editor);
                    }
                    if (!capabilities.completeRename) {
                        return Result<void>::Err(ErrorCode::InvalidState,
                                                 "Rename commit requires an active rename",
                                                 ErrorSubsystem::Editor);
                    }
                    actions.push_back(&intent);
                    return Result<void>::Ok();
                } else if constexpr (std::is_same_v<T, asset_browser::CancelRenameIntent>) {
                    actions.push_back(&intent);
                    return Result<void>::Ok();
                } else if constexpr (std::is_same_v<T, asset_browser::TrashFolderIntent>) {
                    if (!ActionEnabled(asset_browser::Action::Trash, capabilities)) {
                        return Result<void>::Err(ErrorCode::InvalidState,
                                                 "Requested Asset Browser action is unavailable",
                                                 ErrorSubsystem::Editor);
                    }
                    actions.push_back(&intent);
                    return Result<void>::Ok();
                } else if constexpr (std::is_same_v<T, asset_browser::SetSourceScrollIntent>) {
                    if (!std::isfinite(typed.offset) || typed.offset < 0.0F) {
                        return Result<void>::Err(ErrorCode::InvalidData,
                                                 "Asset Browser source scroll is invalid",
                                                 ErrorSubsystem::Editor);
                    }
                    next.surface.sourceScroll = typed.offset;
                    return Result<void>::Ok();
                } else if constexpr (std::is_same_v<T, asset_browser::SetContentScrollIntent>) {
                    next.surface.revealSelection = false;
                    if (!std::isfinite(typed.offset) || typed.offset < 0.0F) {
                        return Result<void>::Err(ErrorCode::InvalidData,
                                                 "Asset Browser content scroll is invalid",
                                                 ErrorSubsystem::Editor);
                    }
                    next.surface.contentScroll = typed.offset;
                    return Result<void>::Ok();
                } else if constexpr (std::is_same_v<T, asset_browser::SetSourcesWidthIntent>) {
                    if (!std::isfinite(typed.width) || typed.width < 0.0F) {
                        return Result<void>::Err(ErrorCode::InvalidData,
                                                 "Asset Browser source width is invalid",
                                                 ErrorSubsystem::Editor);
                    }
                    next.surface.preferredSourcesWidth = typed.width;
                    return Result<void>::Ok();
                } else if constexpr (std::is_same_v<T, asset_browser::SetContextMenuIntent>) {
                    if (static_cast<std::uint8_t>(typed.session.kind) >
                        static_cast<std::uint8_t>(asset_browser::ContextMenuKind::Content)) {
                        return Result<void>::Err(ErrorCode::InvalidData,
                                                 "Asset Browser context menu is invalid",
                                                 ErrorSubsystem::Editor);
                    }
                    next.surface.contextMenu = typed.session;
                    return Result<void>::Ok();
                } else if constexpr (std::is_same_v<T, asset_browser::RequestActionIntent>) {
                    if (!ActionEnabled(typed.action, capabilities)) {
                        return Result<void>::Err(ErrorCode::InvalidState,
                                                 "Requested Asset Browser action is unavailable",
                                                 ErrorSubsystem::Editor);
                    }
                    if (typed.action == asset_browser::Action::Refresh &&
                        projectAssets != nullptr) {
                        refreshRequested = true;
                        return Result<void>::Ok();
                    }
                    if (typed.action == asset_browser::Action::Reimport &&
                        projectAssets != nullptr) {
                        reimportRequested = true;
                        return Result<void>::Ok();
                    }
                    if (typed.action == asset_browser::Action::Import && projectAssets != nullptr &&
                        dialogOwner != nullptr) {
                        importRequested = true;
                        return Result<void>::Ok();
                    }
                    if (typed.action == asset_browser::Action::NewFolder) {
                        actions.push_back(&intent);
                        return Result<void>::Ok();
                    }
                    if (typed.action == asset_browser::Action::Move ||
                        typed.action == asset_browser::Action::Trash ||
                        typed.action == asset_browser::Action::Restore) {
                        actions.push_back(&intent);
                        return Result<void>::Ok();
                    }
                    // Rename reaches the inline editor through BeginRenameIntent; the path form
                    // stays reserved for operations that need a destination or confirmation.
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Asset Browser action has no operation owner",
                                             ErrorSubsystem::Editor);
                } else {
                    static_assert(asset_browser::kUnhandledIntent<T>,
                                  "unhandled asset_browser::Intent alternative");
                    return Result<void>::Ok();
                }
            },
            intent);
        if (applied.IsErr()) {
            return applied;
        }
    }
    if (!actions.empty() && projectAssets == nullptr)
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Asset Browser action has no operation owner",
                                 ErrorSubsystem::Editor);
    if (int(refreshRequested) + int(importRequested) + int(reimportRequested) > 1)
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Asset Browser can start one operation at a time",
                                 ErrorSubsystem::Editor);
    if (reimportRequested) {
        DUCT_TRY_ASSIGN(const auto assetId, AssetIdFromBrowserKey(next.selectedAssetId));
        if (!projection.HasAsset(next.selectedAssetId))
            return Result<void>::Err(ErrorCode::AssetNotFound, "Reimport selection is stale",
                                     ErrorSubsystem::Editor);
        DUCT_TRY(projectAssets->Reimport(assetId));
    } else if (importRequested) {
        if (!next.currentFolderId.starts_with(kProjectContentRootId))
            return Result<void>::Err(ErrorCode::InvalidPath, "Asset folder is outside Content",
                                     ErrorSubsystem::Editor);
        DUCT_TRY_ASSIGN(
            auto folder,
            io::PathFromUtf8(
                std::string_view(next.currentFolderId).substr(kProjectContentRootId.size())));
        DUCT_TRY(projectAssets->BeginImportDialog(*dialogOwner, folder));
    } else if (refreshRequested) {
        DUCT_TRY(projectAssets->Refresh());
    }
    for (const auto* intent : actions) {
        DUCT_TRY(std::visit(
            [&](const auto& typed) -> Result<void> {
                using T = std::decay_t<decltype(typed)>;
                if constexpr (std::is_same_v<T, asset_browser::NewFolderIntent>) {
                    DUCT_TRY(CreateFolder(next, typed.parentFolderId, services));
                } else if constexpr (std::is_same_v<T, asset_browser::BeginRenameIntent>) {
                    StartRename(next, typed, services);
                } else if constexpr (std::is_same_v<T, asset_browser::SetRenameDraftIntent>) {
                    if (nameEdit_ && !nameEdit_->awaitingCatalog)
                        nameEdit_->draft = typed.name;
                } else if constexpr (std::is_same_v<T, asset_browser::CommitRenameIntent>) {
                    DUCT_TRY(CommitRename(*projectAssets));
                } else if constexpr (std::is_same_v<T, asset_browser::CancelRenameIntent>) {
                    if (nameEdit_ && !nameEdit_->awaitingCatalog)
                        nameEdit_.reset();
                } else if constexpr (std::is_same_v<T, asset_browser::TrashFolderIntent>) {
                    PrepareFolderTrash(typed.stableId, services);
                } else if constexpr (std::is_same_v<T, asset_browser::RequestActionIntent>) {
                    if (typed.action == asset_browser::Action::NewFolder) {
                        DUCT_TRY(CreateFolder(next, {}, services));
                    } else {
                        DUCT_TRY(OpenPathForm(typed.action, next, projection, services));
                    }
                }
                return Result<void>::Ok();
            },
            *intent));
    }
    if (nameEdit_ && nameEdit_->kind == AssetBrowserNameEditKind::Asset &&
        !nameEdit_->awaitingCatalog && next.currentFolderId != projection.Model().currentFolderId)
        nameEdit_.reset();
    state = std::move(next);
    return Result<void>::Ok();
}

auto AssetBrowserSession::CommitRename(ProjectAssets& assets) -> Result<void> {
    if (!nameEdit_ || nameEdit_->awaitingCatalog)
        return Result<void>::Err(ErrorCode::InvalidState, "Rename commit requires an active rename",
                                 ErrorSubsystem::Editor);
    if (assets.IsScanning())
        return Result<void>::Err(ErrorCode::InvalidState, "Rename requires an idle project",
                                 ErrorSubsystem::Editor);
    if (nameEdit_->draft == nameEdit_->previousName) {
        nameEdit_.reset();
        return Result<void>::Ok();
    }
    if (auto name = asset_database::ValidateContentName(nameEdit_->draft); name.IsErr()) {
        feedback_ = FormatError(name.GetError());
        nameEdit_->focusRequested = true;
        return Result<void>::Ok();
    }
    const auto& snapshot = assets.Snapshot();
    if (!snapshot) {
        feedback_ = "Rename requires a catalog";
        nameEdit_->focusRequested = true;
        return Result<void>::Ok();
    }
    if (nameEdit_->kind == AssetBrowserNameEditKind::Asset) {
        return CommitAssetRename(*nameEdit_, *snapshot, assets, feedback_);
    }
    DUCT_TRY_ASSIGN(auto relative, ContentRelativeFolderPath(nameEdit_->itemId));
    auto renamed = assets.RenameFolder(relative, nameEdit_->draft);
    if (renamed.IsErr()) {
        feedback_ = FormatError(renamed.GetError());
        nameEdit_->focusRequested = true;
        return Result<void>::Ok();
    }
    // Once the directory exists, subsequent writes are renames, including failure recovery.
    nameEdit_->kind = AssetBrowserNameEditKind::Folder;
    nameEdit_->awaitingCatalog = true;
    nameEdit_->sessionEpoch = snapshot->sessionEpoch;
    nameEdit_->operationId = assets.OperationReceipt().operationId;
    return Result<void>::Ok();
}

auto AssetBrowserSession::CreateFolder(AssetBrowserProductState& state, std::string_view parent,
                                       const AssetBrowserServices& services) -> Result<void> {
    auto& assets = *services.assets;
    if (assets.IsScanning() || nameEdit_) {
        feedback_ = "Folder creation requires an idle project";
        return Result<void>::Ok();
    }
    const auto& snapshot = assets.Snapshot();
    if (services.catalog == nullptr || !snapshot) {
        feedback_ = "Folder creation requires a catalog";
        return Result<void>::Ok();
    }
    const std::string parentId = parent.empty() ? state.currentFolderId : std::string(parent);
    if (!services.catalog->Folders().empty() && !CatalogHasFolder(*services.catalog, parentId)) {
        feedback_ = "Folder creation target does not exist";
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(const auto label, asset_database::NextContentName(
                                          kAssetBrowserNewFolderLabel,
                                          SiblingFolderLabels(*services.catalog, parentId)));
    const auto folderId = MakeContentFolderStableId(parentId, label);
    DUCT_TRY_ASSIGN(auto relative, ContentRelativeFolderPath(folderId));
    auto created = assets.CreateFolder(relative);
    if (parentId != state.currentFolderId)
        Navigate(state, parentId);
    state.collapsedFolderIds.erase(parentId);
    if (created.IsErr()) {
        feedback_ = FormatError(created.GetError());
        return Result<void>::Ok();
    }
    nameEdit_ = AssetBrowserNameEdit{.itemId = folderId,
                                     .parentFolderId = parentId,
                                     .previousName = label,
                                     .draft = label,
                                     .kind = AssetBrowserNameEditKind::CreatedFolder,
                                     .awaitingCatalog = true,
                                     .sessionEpoch = snapshot->sessionEpoch,
                                     .operationId = assets.OperationReceipt().operationId};
    return Result<void>::Ok();
}

void AssetBrowserSession::StartRename(AssetBrowserProductState& state,
                                      const asset_browser::BeginRenameIntent& intent,
                                      const AssetBrowserServices& services) {
    if (services.assets->IsScanning() || nameEdit_) {
        feedback_ = "Rename requires an idle project";
        return;
    }
    if (services.catalog == nullptr) {
        feedback_ = "Rename requires a catalog";
        return;
    }
    const auto& catalog = *services.catalog;
    AssetBrowserNameEdit edit{
        .itemId = intent.stableId, .presentation = intent.presentation, .focusRequested = true};
    if (intent.stableId.starts_with(kProjectContentRootId)) {
        const auto folder =
            std::ranges::find(catalog.Folders(), intent.stableId, &ProjectContentFolder::stableId);
        if (folder == catalog.Folders().end()) {
            feedback_ = "Rename target does not exist";
            return;
        }
        if (folder->parentIndex == asset_browser::kNoFolder) {
            feedback_ = "Content root cannot be renamed";
            return;
        }
        edit.parentFolderId = catalog.Folders()[folder->parentIndex].stableId;
        edit.previousName = folder->label;
        state.selectedFolderId = edit.itemId;
        state.selectedAssetId.clear();
    } else {
        const auto asset =
            std::ranges::find(catalog.Assets(), intent.stableId, &ProjectContentAsset::stableId);
        if (asset == catalog.Assets().end()) {
            feedback_ = "Rename target does not exist";
            return;
        }
        if (!asset->sourceAvailable || asset->trashed) {
            feedback_ = "Asset cannot be renamed";
            return;
        }
        if (asset->bakedLighting || !asset->parentStableId.empty()) {
            feedback_ =
                asset->bakedLighting
                    ? (asset->bakedLighting->kind == resource::asset_kind_ids::kIrradianceVolume
                           ? "Rename the Irradiance Volume in Hierarchy"
                           : "Rename the Reflection Probe in Hierarchy")
                    : "Child assets cannot be renamed";
            return;
        }
        edit.kind = AssetBrowserNameEditKind::Asset;
        edit.previousName = asset->label;
    }
    edit.draft = edit.previousName;
    nameEdit_ = std::move(edit);
}

auto AssetBrowserSession::OpenPathForm(asset_browser::Action action,
                                       const AssetBrowserProductState& state,
                                       const AssetBrowserProjection& projection,
                                       const AssetBrowserServices& services) -> Result<void> {
    auto& assets = *services.assets;
    if (assets.IsScanning())
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Asset operation requires an idle project",
                                 ErrorSubsystem::Editor);
    const auto& snapshot = assets.Snapshot();
    if (!snapshot)
        return Result<void>::Err(ErrorCode::InvalidState, "Asset operation requires a catalog",
                                 ErrorSubsystem::Editor);
    DUCT_TRY_ASSIGN(auto assetId, AssetIdFromBrowserKey(state.selectedAssetId));
    const auto selected = std::ranges::find_if(snapshot->catalog.assets, [&](const auto& record) {
        return record.assetId && *record.assetId == assetId;
    });
    if (selected == snapshot->catalog.assets.end())
        return Result<void>::Err(ErrorCode::InvalidState, "Asset selection is stale",
                                 ErrorSubsystem::Editor);
    DUCT_TRY_ASSIGN(auto sourcePath, io::PathFromUtf8(selected->sourcePath));
    DUCT_TRY_ASSIGN(auto value,
                    io::PathToGenericUtf8((snapshot->catalog.projectRoot / sourcePath)
                                              .lexically_relative(snapshot->catalog.contentRoot)));
    const auto* row = asset_browser::FindAsset(projection.Model(), state.selectedAssetId);
    const std::string displayName = row ? std::string(row->displayLocation) : std::string{};
    pathForm_ = AssetPathForm{.action = action,
                              .assetId = assetId,
                              .value = std::move(value),
                              .displayName = std::move(displayName),
                              .parentFolderId = state.currentFolderId,
                              .dialog = {.sessionEpoch = snapshot->sessionEpoch},
                              .revision = snapshot->revision};
    return Result<void>::Ok();
}

void AssetBrowserSession::PrepareFolderTrash(std::string_view folderId,
                                             const AssetBrowserServices& services) {
    auto& assets = *services.assets;
    if (assets.IsScanning() || nameEdit_) {
        feedback_ = "Folder deletion requires an idle project";
        return;
    }
    const auto& snapshot = assets.Snapshot();
    if (services.catalog == nullptr || !snapshot) {
        feedback_ = "Folder deletion requires a catalog";
        return;
    }
    const auto& folders = services.catalog->Folders();
    const auto folder = std::ranges::find(folders, folderId, &ProjectContentFolder::stableId);
    if (folder == folders.end()) {
        feedback_ = "Folder deletion target does not exist";
        return;
    }
    if (!folder->contentFolder || folder->parentIndex == asset_browser::kNoFolder) {
        feedback_ = "Content root cannot be deleted";
        return;
    }
    if (services.scene == nullptr || services.types == nullptr) {
        feedback_ = "Folder deletion requires an active scene";
        return;
    }
    auto prepared = PrepareFolderTrashConfirmation(assets, folderId, *services.scene,
                                                   *services.types, services.activeSceneSource);
    if (prepared.IsErr()) {
        feedback_ = FormatError(prepared.GetError());
        return;
    }
    auto confirmation = std::move(prepared).Unwrap();
    confirmation.dialog.sessionEpoch = snapshot->sessionEpoch;
    pathForm_ = AssetPathForm{.action = asset_browser::Action::Trash,
                              .value = confirmation.dialog.listing,
                              .parentFolderId = std::move(confirmation.folderId),
                              .dialog = std::move(confirmation.dialog),
                              .revision = snapshot->revision,
                              .folderTrash = true};
}

auto AssetBrowserSession::Poll(AssetBrowserProductState& state, ProjectAssets& assets)
    -> Result<void> {
    const auto& completed = assets.OperationReceipt();
    if (completed.terminal && completed.operationId != 0 &&
        (completed.operationId != feedbackOperationId_ ||
         completed.sessionEpoch != feedbackSessionEpoch_)) {
        feedbackOperationId_ = completed.operationId;
        feedbackSessionEpoch_ = completed.sessionEpoch;
        feedback_ = assets.Diagnostic();
        for (const auto& warning : completed.warnings)
            DUCT_LOG_WARN(log::Category{"AssetBrowser"}, "%s", warning.c_str());
        if (completed.commitState != AssetCommitState::Committed ||
            completed.catalogState == AssetCatalogState::Failed ||
            (assets.Snapshot() && !assets.Snapshot()->catalog.indexDiagnostic.empty())) {
            DUCT_LOG_WARN(log::Category{"AssetBrowser"}, "%s", feedback_.c_str());
        } else if (completed.warnings.empty() && !feedback_.empty()) {
            DUCT_LOG_INFO(log::Category{"AssetBrowser"}, "%s", feedback_.c_str());
        }
    }
    // Receipts for in-flight asset waits are applied here, before this frame's pending exists.
    if (pathForm_ && pathForm_->dialog.phase == AssetPathDialogPhase::Preparing) {
        if (PublishFolderTrashPreview(pathForm_->dialog, assets.TrashPreview()) &&
            pathForm_->folderTrash)
            pathForm_->value = pathForm_->dialog.listing;
    }
    if (pathForm_ && pathForm_->dialog.phase == AssetPathDialogPhase::Executing &&
        !assets.IsScanning()) {
        auto& form = *pathForm_;
        const auto& receipt = assets.OperationReceipt();
        if (form.dialog.refreshOnly) {
            const auto& snapshot = assets.Snapshot();
            if (snapshot && snapshot->sessionEpoch == form.dialog.sessionEpoch &&
                snapshot->revision > form.revision) {
                form.dialog.phase = AssetPathDialogPhase::Completed;
                form.dialog.status.clear();
            } else {
                form.dialog.phase = AssetPathDialogPhase::CatalogRefreshFailed;
                form.dialog.status.clear();
                form.dialog.error = FormatCatalogRefreshFailed(receipt);
                form.dialog.canCommit = true;
            }
        } else {
            ApplyAssetOperationReceipt(form.dialog, receipt, assets.Diagnostic());
        }
    }
    if (!nameEdit_ || !nameEdit_->awaitingCatalog || assets.IsScanning())
        return Result<void>::Ok();
    const auto& snapshot = assets.Snapshot();
    auto& edit = *nameEdit_;
    const auto& receipt = assets.OperationReceipt();
    if (!snapshot || snapshot->sessionEpoch != edit.sessionEpoch) {
        feedback_ = "Asset project session changed";
        nameEdit_.reset();
        return Result<void>::Ok();
    }
    if (receipt.terminal && receipt.operationId == edit.operationId &&
        receipt.commitState == AssetCommitState::Committed) {
        if (receipt.catalogState == AssetCatalogState::Failed) {
            feedback_ = FormatCatalogRefreshFailed(receipt);
            nameEdit_.reset();
            return Result<void>::Ok();
        }
        if (edit.kind == AssetBrowserNameEditKind::Asset) {
            nameEdit_.reset();
            return Result<void>::Ok();
        }
        const bool created = edit.kind == AssetBrowserNameEditKind::CreatedFolder;
        const auto folderId =
            created ? edit.itemId : MakeContentFolderStableId(edit.parentFolderId, edit.draft);
        DUCT_TRY_ASSIGN(const bool found, CatalogContainsRelativeFolder(*snapshot, folderId));
        if (found) {
            if (created) {
                // The frame that submitted creation may have been discarded. Publish the
                // reveal with the receipt as well, so the new folder can receive name input.
                Navigate(state, edit.parentFolderId);
                state.collapsedFolderIds.erase(edit.parentFolderId);
            }
            state.selectedFolderId = folderId;
            state.selectedAssetId.clear();
            if (created) {
                edit.awaitingCatalog = false;
                edit.focusRequested = true;
                return Result<void>::Ok();
            }
        } else if (created) {
            feedback_ = assets.Diagnostic();
        }
        nameEdit_.reset();
    } else {
        feedback_ = assets.Diagnostic();
        if (edit.kind == AssetBrowserNameEditKind::CreatedFolder)
            nameEdit_.reset();
        else {
            edit.awaitingCatalog = false;
            edit.focusRequested = true;
        }
    }
    return Result<void>::Ok();
}

void AssetBrowserSession::CommitPathForm(bool submitted, bool cancelled,
                                         const AssetBrowserServices& services) {
    auto& assets = *services.assets;
    if (nameEdit_)
        nameEdit_->focusRequested = false;
    if (pathForm_ && cancelled) {
        assets.CancelTrashPreview(pathForm_->dialog.previewRequestId);
        pathForm_.reset();
    }
    if (pathForm_ && submitted) {
        auto& form = *pathForm_;
        const auto& snapshot = assets.Snapshot();
        auto created = [&]() -> Result<void> {
            if (!snapshot || snapshot->sessionEpoch != form.dialog.sessionEpoch)
                return Result<void>::Err(ErrorCode::InvalidState, "Asset project session changed",
                                         ErrorSubsystem::Editor);
            if (form.dialog.refreshOnly)
                return assets.Refresh();
            if (form.action == asset_browser::Action::Trash) {
                if (services.scene == nullptr || services.types == nullptr)
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Trash requires an active scene",
                                             ErrorSubsystem::Editor);
                if (form.folderTrash) {
                    if (!form.dialog.canCommit)
                        return Result<void>::Err(ErrorCode::InvalidState,
                                                 "Folder cannot be moved to Trash",
                                                 ErrorSubsystem::Editor);
                    DUCT_TRY_ASSIGN(auto relative, ContentRelativeFolderPath(form.parentFolderId));
                    return assets.TrashFolder(relative, *services.scene, *services.types,
                                              services.activeSceneSource);
                }
                return assets.Trash(form.assetId, *services.scene, *services.types);
            }
            if (form.action == asset_browser::Action::Restore)
                return assets.Restore(form.assetId);
            DUCT_TRY_ASSIGN(auto name, io::PathFromUtf8(form.value));
            if (name.empty() || name == "." || name == "..")
                return Result<void>::Err(ErrorCode::InvalidState, "Enter a destination folder",
                                         ErrorSubsystem::Editor);
            return assets.Move(form.assetId, name);
        }();
        if (created.IsErr())
            ApplyAssetOperationFailure(form.dialog, created.GetError());
        else {
            form.dialog.phase = AssetPathDialogPhase::Executing;
            form.dialog.status = std::string(kAssetBrowserApplyingAssetOperation);
            form.dialog.error.clear();
            form.revision = snapshot->revision;
            form.dialog.operationId = assets.OperationReceipt().operationId;
        }
    }
}

auto AssetBrowserSession::CanImport(const AssetBrowserProjection& projection,
                                    asset_browser::Capabilities capabilities) const -> bool {
    const auto& model = projection.Model();
    const auto current = std::ranges::find(model.folders, model.currentFolderId,
                                           &asset_browser::FolderModel::stableId);
    return !nameEdit_ && !pathForm_ && capabilities.importAssets &&
           current != model.folders.end() && current->contentFolder;
}

void AssetBrowserSession::QueuePaneAction(std::string_view action,
                                          const AssetBrowserProjection& projection,
                                          asset_browser::Capabilities capabilities,
                                          std::vector<asset_browser::Intent>& intents) const {
    if (nameEdit_ || pathForm_)
        return;
    const auto& model = projection.Model();
    const auto selected = std::ranges::find(model.folders, model.selectedFolderId,
                                            &asset_browser::FolderModel::stableId);
    const auto current = std::ranges::find(model.folders, model.currentFolderId,
                                           &asset_browser::FolderModel::stableId);
    const bool editable = selected != model.folders.end() && selected->contentFolder &&
                          selected->parentIndex != asset_browser::kNoFolder;
    if (action == editor_framework::kImportAssetAction) {
        if (CanImport(projection, capabilities))
            intents.emplace_back(
                asset_browser::RequestActionIntent{.action = asset_browser::Action::Import});
    } else if (action == editor_framework::kDeleteAction) {
        if (editable && capabilities.trashAssets)
            intents.emplace_back(asset_browser::TrashFolderIntent{std::string(selected->stableId)});
    } else if (action == editor_framework::kRenameAction) {
        if (editable && capabilities.beginRename) {
            intents.emplace_back(asset_browser::BeginRenameIntent{
                .stableId = std::string(selected->stableId),
                .presentation =
                    asset_browser::RenamePresentationForFolder(model, selected->stableId)});
        } else {
            const auto* asset = asset_browser::FindAsset(model, model.selectedAssetId);
            if (asset != nullptr && asset_browser::AssetAllowsInlineRename(*asset) &&
                capabilities.beginRename) {
                intents.emplace_back(asset_browser::BeginRenameIntent{
                    .stableId = std::string(asset->stableId),
                    .presentation =
                        asset_browser::RenamePresentationForAsset(model, asset->stableId)});
            }
        }
    } else if (action == "duct.action.folder.create") {
        if (current != model.folders.end() && current->contentFolder && capabilities.createFolder)
            intents.emplace_back(asset_browser::NewFolderIntent{std::string(current->stableId)});
    } else if (action == "duct.action.folder.open") {
        if (selected != model.folders.end())
            intents.emplace_back(
                asset_browser::NavigateFolderIntent{std::string(selected->stableId)});
    } else if (action == "duct.action.folder.parent") {
        if (current != model.folders.end() && current->parentIndex != asset_browser::kNoFolder)
            intents.emplace_back(asset_browser::NavigateFolderIntent{
                std::string(model.folders[current->parentIndex].stableId)});
    } else {
        return;
    }
    return;
}

} // namespace duct::editor
