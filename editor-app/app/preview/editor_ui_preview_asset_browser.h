#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace duct::editor {

enum class EditorUiPreviewAssetViewMode : std::uint8_t {
    Grid,
    List,
};

enum class EditorUiPreviewAssetFilter : std::uint8_t {
    All,
    StaticMesh,
    Prefab,
    Material,
    Texture,
};

enum class EditorUiPreviewAssetSort : std::uint8_t {
    Name,
    Type,
};

struct EditorUiPreviewAssetBrowserState {
    static constexpr std::size_t kFolderCount = 11;
    static constexpr std::size_t kHistoryCapacity = 16;

    std::size_t folder = 3;
    std::array<std::size_t, kHistoryCapacity> history{3};
    std::size_t historyCount = 1;
    std::size_t historyCursor = 0;
    std::array<bool, kFolderCount> folderExpanded{
        false, true, true, false, false, false, false, false, false, false, false};
    std::size_t selectedAsset = 6;
    EditorUiPreviewAssetViewMode viewMode = EditorUiPreviewAssetViewMode::Grid;
    EditorUiPreviewAssetFilter filter = EditorUiPreviewAssetFilter::All;
    EditorUiPreviewAssetSort sort = EditorUiPreviewAssetSort::Name;
    std::size_t thumbnailSize = 1;
    float sourcesWidth = 232.0F;
    float sourceScroll = 0.0F;
    float contentScroll = 0.0F;
    bool sourcesOpen = true;
    bool searchFocused = false;
    bool addMenuOpen = false;
    bool filterMenuOpen = false;
    bool sortMenuOpen = false;
    std::string search;
    std::string actionStatus;
};

struct EditorUiPreviewAssetContentLayout {
    bool scrollbarVisible = false;
    float contentWidth = 0.0F;
    float itemWidth = 0.0F;
    float itemHeight = 0.0F;
    float contentHeight = 0.0F;
    float maxScroll = 0.0F;
    std::size_t columns = 1;
};

void NavigateEditorUiPreviewAssetFolder(EditorUiPreviewAssetBrowserState& state,
                                        std::size_t folder);
[[nodiscard]] auto CanNavigateEditorUiPreviewAssetBack(
    const EditorUiPreviewAssetBrowserState& state) noexcept -> bool;
[[nodiscard]] auto CanNavigateEditorUiPreviewAssetForward(
    const EditorUiPreviewAssetBrowserState& state) noexcept -> bool;
void NavigateEditorUiPreviewAssetBack(EditorUiPreviewAssetBrowserState& state);
void NavigateEditorUiPreviewAssetForward(EditorUiPreviewAssetBrowserState& state);

[[nodiscard]] auto ComputeEditorUiPreviewAssetContentLayout(
    float availableWidth, float availableHeight, std::size_t itemCount,
    EditorUiPreviewAssetViewMode viewMode, std::size_t thumbnailSize)
    -> EditorUiPreviewAssetContentLayout;

} // namespace duct::editor
