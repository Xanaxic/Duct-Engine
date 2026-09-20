#include "editor_asset_browser_intent_dispatcher.h"
#include "editor-app/app/product/editor_project_assets.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"

#include <algorithm>
#include <cmath>
#include <ranges>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace duct::editor {

namespace {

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
    state.surface.openMenu = asset_browser::Menu::None;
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

auto DispatchAssetBrowserIntents(AssetBrowserProductState& state,
                                 const AssetBrowserProjection& projection,
                                 std::span<const asset_browser::Intent> intents,
                                 asset_browser::Capabilities capabilities,
                                 ProjectAssets* projectAssets, platform::Window* dialogOwner,
                                 AssetBrowserDispatchResult* dispatched) -> Result<void> {
    AssetBrowserProductState next = state;
    bool refreshRequested = false;
    bool importRequested = false;
    bool reimportRequested = false;
    AssetBrowserDispatchResult composition;
    const auto takeComposition = [&](AssetBrowserCompositionAction action) -> Result<void> {
        if (dispatched == nullptr)
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Asset Browser action has no operation owner",
                                     ErrorSubsystem::Editor);
        composition.composition.push_back(std::move(action));
        return Result<void>::Ok();
    };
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
                    next.surface.openMenu = asset_browser::Menu::None;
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
                    next.surface.openMenu = asset_browser::Menu::None;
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
                    return takeComposition({
                        .kind = AssetBrowserCompositionKind::CreateFolder,
                        .action = asset_browser::Action::NewFolder,
                        .stableId = typed.parentFolderId,
                    });
                } else if constexpr (std::is_same_v<T, asset_browser::BeginRenameIntent>) {
                    if (!capabilities.beginRename) {
                        return Result<void>::Err(ErrorCode::InvalidState,
                                                 "Requested Asset Browser action is unavailable",
                                                 ErrorSubsystem::Editor);
                    }
                    return takeComposition({
                        .kind = AssetBrowserCompositionKind::BeginRename,
                        .action = asset_browser::Action::Rename,
                        .presentation = typed.presentation,
                        .stableId = typed.stableId,
                    });
                } else if constexpr (std::is_same_v<T, asset_browser::SetRenameDraftIntent>) {
                    return takeComposition({
                        .kind = AssetBrowserCompositionKind::SetRenameDraft,
                        .name = typed.name,
                    });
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
                    return takeComposition({
                        .kind = AssetBrowserCompositionKind::CommitRename,
                        .action = asset_browser::Action::Rename,
                    });
                } else if constexpr (std::is_same_v<T, asset_browser::CancelRenameIntent>) {
                    return takeComposition({
                        .kind = AssetBrowserCompositionKind::CancelRename,
                    });
                } else if constexpr (std::is_same_v<T, asset_browser::TrashFolderIntent>) {
                    if (!ActionEnabled(asset_browser::Action::Trash, capabilities)) {
                        return Result<void>::Err(ErrorCode::InvalidState,
                                                 "Requested Asset Browser action is unavailable",
                                                 ErrorSubsystem::Editor);
                    }
                    return takeComposition({
                        .kind = AssetBrowserCompositionKind::TrashFolder,
                        .action = asset_browser::Action::Trash,
                        .stableId = typed.stableId,
                    });
                } else if constexpr (std::is_same_v<T, asset_browser::SetSourceScrollIntent>) {
                    if (!std::isfinite(typed.offset) || typed.offset < 0.0F) {
                        return Result<void>::Err(ErrorCode::InvalidData,
                                                 "Asset Browser source scroll is invalid",
                                                 ErrorSubsystem::Editor);
                    }
                    next.surface.sourceScroll = typed.offset;
                    return Result<void>::Ok();
                } else if constexpr (std::is_same_v<T, asset_browser::SetContentScrollIntent>) {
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
                } else if constexpr (std::is_same_v<T, asset_browser::SetOpenMenuIntent>) {
                    if (static_cast<std::uint8_t>(typed.menu) >
                        static_cast<std::uint8_t>(asset_browser::Menu::Filter)) {
                        return Result<void>::Err(ErrorCode::InvalidData,
                                                 "Asset Browser menu is invalid",
                                                 ErrorSubsystem::Editor);
                    }
                    next.surface.openMenu = typed.menu;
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
                        return takeComposition({
                            .kind = AssetBrowserCompositionKind::CreateFolder,
                            .action = asset_browser::Action::NewFolder,
                        });
                    }
                    if (typed.action == asset_browser::Action::Move ||
                        typed.action == asset_browser::Action::Trash ||
                        typed.action == asset_browser::Action::Restore) {
                        return takeComposition({
                            .kind = AssetBrowserCompositionKind::OpenAssetPathForm,
                            .action = typed.action,
                        });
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
    if (dispatched != nullptr)
        *dispatched = std::move(composition);
    state = std::move(next);
    return Result<void>::Ok();
}

} // namespace duct::editor
