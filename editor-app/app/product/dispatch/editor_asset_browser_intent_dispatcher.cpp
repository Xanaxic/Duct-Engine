#include "editor_asset_browser_intent_dispatcher.h"
#include "editor-app/app/product/editor_project_assets.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"

#include <algorithm>
#include <cmath>
#include <type_traits>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto IsValidFilter(EditorAssetBrowserFilter value) noexcept -> bool {
    return static_cast<std::uint8_t>(value) <=
           static_cast<std::uint8_t>(EditorAssetBrowserFilter::Texture);
}
[[nodiscard]] auto IsValidSort(EditorAssetBrowserSort value) noexcept -> bool {
    return static_cast<std::uint8_t>(value) <=
           static_cast<std::uint8_t>(EditorAssetBrowserSort::Type);
}
[[nodiscard]] auto IsValidView(EditorAssetBrowserViewMode value) noexcept -> bool {
    return static_cast<std::uint8_t>(value) <=
           static_cast<std::uint8_t>(EditorAssetBrowserViewMode::List);
}
[[nodiscard]] auto IsValidThumbnail(EditorAssetBrowserThumbnailSize value) noexcept -> bool {
    return static_cast<std::uint8_t>(value) <=
           static_cast<std::uint8_t>(EditorAssetBrowserThumbnailSize::Large);
}

void Navigate(EditorAssetBrowserProductState& state, std::string stableId) {
    if (stableId != state.currentFolderId) {
        state.history.resize(state.historyIndex + 1);
        state.history.push_back(stableId);
        ++state.historyIndex;
        state.currentFolderId = stableId;
        state.surface.contentScroll = 0.0F;
        state.surface.openMenu = EditorAssetBrowserMenu::None;
    }
    state.selectedAssetId.clear();
    state.selectedFolderId = state.currentFolderId;
}

[[nodiscard]] auto ActionEnabled(EditorAssetBrowserAction action,
                                 EditorAssetBrowserCapabilities capabilities) noexcept -> bool {
    switch (action) {
    case EditorAssetBrowserAction::Refresh:
        return capabilities.refresh;
    case EditorAssetBrowserAction::Reimport:
        return capabilities.reimport;
    case EditorAssetBrowserAction::Import:
        return capabilities.importAssets;
    case EditorAssetBrowserAction::Trash:
        return capabilities.trashAssets;
    case EditorAssetBrowserAction::Restore:
        return capabilities.restoreAssets;
    case EditorAssetBrowserAction::Rename:
        return capabilities.renameAssets;
    case EditorAssetBrowserAction::Move:
        return capabilities.moveAssets;
    case EditorAssetBrowserAction::NewFolder:
        return capabilities.createFolder;
    case EditorAssetBrowserAction::NewMaterial:
        return capabilities.createMaterial;
    case EditorAssetBrowserAction::NewPrefab:
        return capabilities.createPrefab;
    }
    return false;
}

[[nodiscard]] auto CompositionOwnerMissing() -> Result<void> {
    return Result<void>::Err(ErrorCode::InvalidState,
                             "Asset Browser action has no operation owner",
                             ErrorSubsystem::Editor);
}

} // namespace

auto DispatchEditorAssetBrowserIntents(EditorAssetBrowserProductState& state,
                                       const EditorAssetBrowserProjection& projection,
                                       std::span<const EditorAssetBrowserIntent> intents,
                                       EditorAssetBrowserCapabilities capabilities,
                                       EditorProjectAssets* projectAssets,
                                       platform::Window* dialogOwner,
                                       EditorAssetBrowserDispatchResult* dispatched)
    -> Result<void> {
    EditorAssetBrowserProductState next = state;
    bool refreshRequested = false;
    bool importRequested = false;
    bool reimportRequested = false;
    EditorAssetBrowserDispatchResult composition;
    const auto takeComposition = [&](EditorAssetBrowserCompositionAction action) -> Result<void> {
        if (dispatched == nullptr)
            return CompositionOwnerMissing();
        composition.composition.push_back(std::move(action));
        return Result<void>::Ok();
    };
    for (const auto& intent : intents) {
        auto applied = std::visit(
            [&](const auto& typed) -> Result<void> {
                using T = std::decay_t<decltype(typed)>;
                if constexpr (std::is_same_v<T, EditorNewAssetBrowserFolderIntent>) {
                    if (!ActionEnabled(EditorAssetBrowserAction::NewFolder, capabilities)) {
                        return Result<void>::Err(ErrorCode::InvalidState,
                                                 "Requested Asset Browser action is unavailable",
                                                 ErrorSubsystem::Editor);
                    }
                    return takeComposition({
                        .kind = EditorAssetBrowserCompositionKind::CreateFolder,
                        .action = EditorAssetBrowserAction::NewFolder,
                        .folderId = typed.parentFolderId,
                    });
                } else if constexpr (std::is_same_v<T, EditorBeginAssetBrowserFolderRenameIntent>) {
                    if (!capabilities.beginFolderRename) {
                        return Result<void>::Err(ErrorCode::InvalidState,
                                                 "Requested Asset Browser action is unavailable",
                                                 ErrorSubsystem::Editor);
                    }
                    return takeComposition({
                        .kind = EditorAssetBrowserCompositionKind::BeginFolderRename,
                        .action = EditorAssetBrowserAction::Rename,
                        .folderId = typed.stableId,
                    });
                } else if constexpr (std::is_same_v<T,
                                                    EditorSetAssetBrowserFolderRenameDraftIntent>) {
                    return takeComposition({
                        .kind = EditorAssetBrowserCompositionKind::SetFolderRenameDraft,
                        .name = typed.name,
                    });
                } else if constexpr (std::is_same_v<T, EditorCommitAssetBrowserFolderRenameIntent>) {
                    if (projectAssets != nullptr && projectAssets->IsScanning()) {
                        return Result<void>::Err(ErrorCode::InvalidState,
                                                 "Folder rename requires an idle project",
                                                 ErrorSubsystem::Editor);
                    }
                    if (!capabilities.completeFolderRename) {
                        return Result<void>::Err(
                            ErrorCode::InvalidState,
                            "Folder rename commit requires an active folder rename",
                            ErrorSubsystem::Editor);
                    }
                    return takeComposition({
                        .kind = EditorAssetBrowserCompositionKind::CommitFolderRename,
                        .action = EditorAssetBrowserAction::Rename,
                    });
                } else if constexpr (std::is_same_v<T, EditorCancelAssetBrowserFolderRenameIntent>) {
                    return takeComposition({
                        .kind = EditorAssetBrowserCompositionKind::CancelFolderRename,
                    });
                } else if constexpr (std::is_same_v<T, EditorTrashAssetBrowserFolderIntent>) {
                    if (!ActionEnabled(EditorAssetBrowserAction::Trash, capabilities)) {
                        return Result<void>::Err(ErrorCode::InvalidState,
                                                 "Requested Asset Browser action is unavailable",
                                                 ErrorSubsystem::Editor);
                    }
                    return takeComposition({
                        .kind = EditorAssetBrowserCompositionKind::TrashFolder,
                        .action = EditorAssetBrowserAction::Trash,
                        .folderId = typed.stableId,
                    });
                } else {
                if constexpr (std::is_same_v<T, EditorNavigateAssetBrowserBackIntent>) {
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
                } else if constexpr (std::is_same_v<T, EditorNavigateAssetBrowserForwardIntent>) {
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
                } else if constexpr (std::is_same_v<T, EditorNavigateAssetBrowserFolderIntent>) {
                    if (!projection.HasFolder(typed.stableId)) {
                        return Result<void>::Err(ErrorCode::FileNotFound,
                                                 "Asset Browser target folder does not exist",
                                                 ErrorSubsystem::Editor);
                    }
                    Navigate(next, typed.stableId);
                } else if constexpr (std::is_same_v<T, EditorSetAssetBrowserSearchIntent>) {
                    next.search = typed.search;
                    next.surface.contentScroll = 0.0F;
                } else if constexpr (std::is_same_v<T, EditorSetAssetBrowserFilterIntent>) {
                    if (!IsValidFilter(typed.filter)) {
                        return Result<void>::Err(ErrorCode::InvalidData,
                                                 "Asset Browser filter is invalid",
                                                 ErrorSubsystem::Editor);
                    }
                    next.filter = typed.filter;
                    next.surface.contentScroll = 0.0F;
                } else if constexpr (std::is_same_v<T, EditorSetAssetBrowserSortIntent>) {
                    if (!IsValidSort(typed.sort)) {
                        return Result<void>::Err(ErrorCode::InvalidData,
                                                 "Asset Browser sort is invalid",
                                                 ErrorSubsystem::Editor);
                    }
                    next.sort = typed.sort;
                } else if constexpr (std::is_same_v<T, EditorSetAssetBrowserViewModeIntent>) {
                    if (!IsValidView(typed.viewMode)) {
                        return Result<void>::Err(ErrorCode::InvalidData,
                                                 "Asset Browser view is invalid",
                                                 ErrorSubsystem::Editor);
                    }
                    next.viewMode = typed.viewMode;
                    next.surface.contentScroll = 0.0F;
                } else if constexpr (std::is_same_v<T, EditorSetAssetBrowserThumbnailSizeIntent>) {
                    if (!IsValidThumbnail(typed.thumbnailSize)) {
                        return Result<void>::Err(ErrorCode::InvalidData,
                                                 "Asset Browser thumbnail size is invalid",
                                                 ErrorSubsystem::Editor);
                    }
                    next.thumbnailSize = typed.thumbnailSize;
                } else if constexpr (std::is_same_v<T, EditorSetAssetBrowserSourcesOpenIntent>) {
                    next.surface.sourcesOpen = typed.open;
                } else if constexpr (std::is_same_v<T, EditorSetAssetBrowserFolderExpandedIntent>) {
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
                } else if constexpr (std::is_same_v<T, EditorSetAssetBrowserAssetExpandedIntent>) {
                    if (!typed.stableId.empty() &&
                        !projection.HasCurrentFolderAsset(typed.stableId)) {
                        return Result<void>::Err(
                            ErrorCode::AssetNotFound,
                            "Asset Browser expand target is not in this folder",
                            ErrorSubsystem::Editor);
                    }
                    if (typed.expanded) {
                        next.expandedAssetIds.insert(typed.stableId);
                    } else {
                        next.expandedAssetIds.erase(typed.stableId);
                    }
                } else if constexpr (std::is_same_v<T, EditorSelectAssetBrowserAssetIntent>) {
                    if (!typed.stableId.empty() &&
                        !projection.HasCurrentFolderAsset(typed.stableId)) {
                        return Result<void>::Err(ErrorCode::AssetNotFound,
                                                 "Asset Browser selection is not in this folder",
                                                 ErrorSubsystem::Editor);
                    }
                    next.selectedAssetId = typed.stableId;
                    next.selectedFolderId.clear();
                } else if constexpr (std::is_same_v<T, EditorSelectAssetBrowserFolderIntent>) {
                    if (!projection.HasFolder(typed.stableId)) {
                        return Result<void>::Err(ErrorCode::FileNotFound,
                                                 "Asset Browser folder selection does not exist",
                                                 ErrorSubsystem::Editor);
                    }
                    next.selectedFolderId = typed.stableId;
                    next.selectedAssetId.clear();
                } else if constexpr (std::is_same_v<T, EditorSetAssetBrowserSourceScrollIntent>) {
                    if (!std::isfinite(typed.offset) || typed.offset < 0.0F) {
                        return Result<void>::Err(ErrorCode::InvalidData,
                                                 "Asset Browser source scroll is invalid",
                                                 ErrorSubsystem::Editor);
                    }
                    next.surface.sourceScroll = typed.offset;
                } else if constexpr (std::is_same_v<T, EditorSetAssetBrowserContentScrollIntent>) {
                    if (!std::isfinite(typed.offset) || typed.offset < 0.0F) {
                        return Result<void>::Err(ErrorCode::InvalidData,
                                                 "Asset Browser content scroll is invalid",
                                                 ErrorSubsystem::Editor);
                    }
                    next.surface.contentScroll = typed.offset;
                } else if constexpr (std::is_same_v<T, EditorSetAssetBrowserSourcesWidthIntent>) {
                    if (!std::isfinite(typed.width) || typed.width < 0.0F) {
                        return Result<void>::Err(ErrorCode::InvalidData,
                                                 "Asset Browser source width is invalid",
                                                 ErrorSubsystem::Editor);
                    }
                    next.surface.preferredSourcesWidth = typed.width;
                } else if constexpr (std::is_same_v<T, EditorSetAssetBrowserOpenMenuIntent>) {
                    if (static_cast<std::uint8_t>(typed.menu) >
                        static_cast<std::uint8_t>(EditorAssetBrowserMenu::Filter)) {
                        return Result<void>::Err(ErrorCode::InvalidData,
                                                 "Asset Browser menu is invalid",
                                                 ErrorSubsystem::Editor);
                    }
                    next.surface.openMenu = typed.menu;
                } else if constexpr (std::is_same_v<T, EditorRequestAssetBrowserActionIntent>) {
                    if (!ActionEnabled(typed.action, capabilities)) {
                        return Result<void>::Err(ErrorCode::InvalidState,
                                                 "Requested Asset Browser action is unavailable",
                                                 ErrorSubsystem::Editor);
                    }
                    if (typed.action == EditorAssetBrowserAction::Refresh &&
                        projectAssets != nullptr) {
                        refreshRequested = true;
                    } else if (typed.action == EditorAssetBrowserAction::Reimport &&
                               projectAssets != nullptr) {
                        reimportRequested = true;
                    } else if (typed.action == EditorAssetBrowserAction::Import &&
                               projectAssets != nullptr && dialogOwner != nullptr) {
                        importRequested = true;
                    } else if (typed.action == EditorAssetBrowserAction::NewFolder) {
                        return takeComposition({
                            .kind = EditorAssetBrowserCompositionKind::CreateFolder,
                            .action = EditorAssetBrowserAction::NewFolder,
                        });
                    } else if (typed.action == EditorAssetBrowserAction::Rename ||
                               typed.action == EditorAssetBrowserAction::Move ||
                               typed.action == EditorAssetBrowserAction::Trash ||
                               typed.action == EditorAssetBrowserAction::Restore) {
                        return takeComposition({
                            .kind = EditorAssetBrowserCompositionKind::OpenAssetPathForm,
                            .action = typed.action,
                        });
                    } else {
                        return CompositionOwnerMissing();
                    }
                }
                return Result<void>::Ok();
                }
            },
            intent);
        if (applied.IsErr()) {
            return applied;
        }
    }
    if (int(refreshRequested) + int(importRequested) + int(reimportRequested) > 1)
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Asset Browser can start one operation at a time",
                                 ErrorSubsystem::Editor);
    if (reimportRequested) {
        if (!projection.HasCurrentFolderAsset(next.selectedAssetId))
            return Result<void>::Err(ErrorCode::AssetNotFound, "Reimport selection is stale",
                                     ErrorSubsystem::Editor);
        DUCT_TRY(projectAssets->Reimport(next.selectedAssetId));
    } else if (importRequested) {
        if (!next.currentFolderId.starts_with(kEditorProjectContentRootId))
            return Result<void>::Err(ErrorCode::InvalidPath, "Asset folder is outside Content",
                                     ErrorSubsystem::Editor);
        DUCT_TRY_ASSIGN(
            auto folder,
            io::PathFromUtf8(
                std::string_view(next.currentFolderId).substr(kEditorProjectContentRootId.size())));
        DUCT_TRY(projectAssets->BeginImportDialog(*dialogOwner, folder));
    } else if (refreshRequested) {
        DUCT_TRY(projectAssets->Refresh());
    }
    if (dispatched != nullptr)
        *dispatched = std::move(composition);
    state = std::move(next);
    return Result<void>::Ok();
}

} // namespace duct::editor
