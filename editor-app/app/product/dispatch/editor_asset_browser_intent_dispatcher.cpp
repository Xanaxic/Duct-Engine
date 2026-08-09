#include "editor_asset_browser_intent_dispatcher.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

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
    if (stableId == state.currentFolderId) {
        return;
    }
    state.history.resize(state.historyIndex + 1);
    state.history.push_back(stableId);
    ++state.historyIndex;
    state.currentFolderId = std::move(stableId);
    state.selectedAssetId.clear();
    state.surface.contentScroll = 0.0F;
    state.surface.openMenu = EditorAssetBrowserMenu::None;
}

[[nodiscard]] auto ActionEnabled(EditorAssetBrowserAction action,
                                 EditorAssetBrowserCapabilities capabilities) noexcept -> bool {
    switch (action) {
    case EditorAssetBrowserAction::Import:
        return capabilities.importAssets;
    case EditorAssetBrowserAction::NewFolder:
        return capabilities.createFolder;
    case EditorAssetBrowserAction::NewMaterial:
        return capabilities.createMaterial;
    case EditorAssetBrowserAction::NewPrefab:
        return capabilities.createPrefab;
    }
    return false;
}

} // namespace

auto DispatchEditorAssetBrowserIntents(EditorAssetBrowserProductState& state,
                                       const EditorAssetBrowserProjection& projection,
                                       std::span<const EditorAssetBrowserIntent> intents,
                                       EditorAssetBrowserCapabilities capabilities)
    -> Result<void> {
    EditorAssetBrowserProductState next = state;
    for (const auto& intent : intents) {
        auto applied = std::visit(
            [&](const auto& typed) -> Result<void> {
                using T = std::decay_t<decltype(typed)>;
                if constexpr (std::is_same_v<T, EditorNavigateAssetBrowserBackIntent>) {
                    if (next.historyIndex == 0) {
                        return Result<void>::Err(ErrorCode::InvalidState,
                                                 "Asset Browser cannot navigate back",
                                                 ErrorSubsystem::Editor);
                    }
                    --next.historyIndex;
                    next.currentFolderId = next.history[next.historyIndex];
                    next.selectedAssetId.clear();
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
                } else if constexpr (std::is_same_v<T, EditorSelectAssetBrowserAssetIntent>) {
                    if (!typed.stableId.empty() &&
                        !projection.HasCurrentFolderAsset(typed.stableId)) {
                        return Result<void>::Err(ErrorCode::AssetNotFound,
                                                 "Asset Browser selection is not in this folder",
                                                 ErrorSubsystem::Editor);
                    }
                    next.selectedAssetId = typed.stableId;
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
                    const bool anyCreate = capabilities.createFolder ||
                                           capabilities.createMaterial || capabilities.createPrefab;
                    if (typed.menu == EditorAssetBrowserMenu::Add && !anyCreate) {
                        return Result<void>::Err(ErrorCode::InvalidState,
                                                 "Asset creation is unavailable",
                                                 ErrorSubsystem::Editor);
                    }
                    next.surface.openMenu = typed.menu;
                } else if constexpr (std::is_same_v<T, EditorRequestAssetBrowserActionIntent>) {
                    if (!ActionEnabled(typed.action, capabilities)) {
                        return Result<void>::Err(ErrorCode::InvalidState,
                                                 "Requested Asset Browser action is unavailable",
                                                 ErrorSubsystem::Editor);
                    }
                }
                return Result<void>::Ok();
            },
            intent);
        if (applied.IsErr()) {
            return applied;
        }
    }
    state = std::move(next);
    return Result<void>::Ok();
}

} // namespace duct::editor
