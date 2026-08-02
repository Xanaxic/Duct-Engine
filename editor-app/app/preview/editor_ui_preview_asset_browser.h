#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_asset_browser_surface.h"

#include <array>
#include <cstddef>
#include <string>

namespace duct::editor {

using EditorUiPreviewAssetViewMode = EditorAssetBrowserViewMode;
using EditorUiPreviewAssetFilter = EditorAssetBrowserFilter;
using EditorUiPreviewAssetSort = EditorAssetBrowserSort;

inline constexpr std::size_t kEditorUiPreviewAssetCount = 12;

struct EditorUiPreviewAssetBrowserState {
    static constexpr std::size_t kFolderCount = 11;
    static constexpr std::size_t kHistoryCapacity = 16;

    std::size_t folder = 3;
    std::array<std::size_t, kHistoryCapacity> history{3};
    std::size_t historyCount = 1;
    std::size_t historyCursor = 0;
    std::array<bool, kFolderCount> folderExpanded{false, true,  true,  false, false, false,
                                                  false, false, false, false, false};
    std::size_t selectedAsset = 6;
    EditorUiPreviewAssetViewMode viewMode = EditorUiPreviewAssetViewMode::Grid;
    EditorUiPreviewAssetFilter filter = EditorUiPreviewAssetFilter::All;
    EditorUiPreviewAssetSort sort = EditorUiPreviewAssetSort::Name;
    EditorAssetBrowserThumbnailSize thumbnailSize = EditorAssetBrowserThumbnailSize::Medium;
    EditorAssetBrowserUiState uiState{};
    std::string search;
    std::string actionStatus;
};

struct EditorUiPreviewAssetBrowserFrameModel {
    std::array<EditorAssetBrowserFolderModel, EditorUiPreviewAssetBrowserState::kFolderCount>
        folders{};
    std::array<EditorAssetBrowserAssetModel, kEditorUiPreviewAssetCount> assets{};
    std::size_t assetCount = 0;

    [[nodiscard]] auto Model(const EditorUiPreviewAssetBrowserState& state) const
        -> EditorAssetBrowserModel;
};

void NavigateEditorUiPreviewAssetFolder(EditorUiPreviewAssetBrowserState& state,
                                        std::size_t folder);
[[nodiscard]] auto
CanNavigateEditorUiPreviewAssetBack(const EditorUiPreviewAssetBrowserState& state) noexcept -> bool;
[[nodiscard]] auto
CanNavigateEditorUiPreviewAssetForward(const EditorUiPreviewAssetBrowserState& state) noexcept
    -> bool;
void NavigateEditorUiPreviewAssetBack(EditorUiPreviewAssetBrowserState& state);
void NavigateEditorUiPreviewAssetForward(EditorUiPreviewAssetBrowserState& state);

[[nodiscard]] auto
BuildEditorUiPreviewAssetBrowserFrameModel(const EditorUiPreviewAssetBrowserState& state)
    -> Result<EditorUiPreviewAssetBrowserFrameModel>;
[[nodiscard]] auto ApplyEditorUiPreviewAssetBrowserResult(EditorUiPreviewAssetBrowserState& state,
                                                          const EditorAssetBrowserResult& result)
    -> Result<void>;

} // namespace duct::editor
