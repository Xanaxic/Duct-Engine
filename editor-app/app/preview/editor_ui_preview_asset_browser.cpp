#include "editor_ui_preview_asset_browser.h"

#include <algorithm>
#include <array>

namespace duct::editor {

namespace {

constexpr float kScrollbarWidth = 11.0F;
constexpr float kGridGap = 10.0F;
constexpr std::array<float, 3> kThumbnailWidths{88.0F, 112.0F, 140.0F};
constexpr float kListRowHeight = 24.0F;

[[nodiscard]] auto ComputeGridMetrics(float width, std::size_t itemCount,
                                      std::size_t thumbnailSize)
    -> EditorUiPreviewAssetContentLayout {
    EditorUiPreviewAssetContentLayout layout{};
    layout.contentWidth = std::max(1.0F, width);
    layout.itemWidth = kThumbnailWidths[std::min(thumbnailSize, kThumbnailWidths.size() - 1)];
    layout.itemHeight = layout.itemWidth * 0.62F + 38.0F;
    const float usableWidth = std::max(layout.itemWidth, layout.contentWidth - 20.0F);
    layout.columns = std::max<std::size_t>(
        1, static_cast<std::size_t>((usableWidth + kGridGap) / (layout.itemWidth + kGridGap)));
    const std::size_t rows =
        itemCount == 0 ? 0 : (itemCount + layout.columns - 1) / layout.columns;
    layout.contentHeight =
        rows == 0 ? 0.0F
                  : 10.0F + static_cast<float>(rows) * (layout.itemHeight + kGridGap) - kGridGap +
                        10.0F;
    return layout;
}

} // namespace

void NavigateEditorUiPreviewAssetFolder(EditorUiPreviewAssetBrowserState& state,
                                        std::size_t folder) {
    folder = std::min(folder, EditorUiPreviewAssetBrowserState::kFolderCount - 1);
    if (folder == state.folder) {
        return;
    }
    state.historyCount = std::min(state.historyCount, state.historyCursor + 1);
    if (state.historyCount == state.history.size()) {
        std::move(state.history.begin() + 1, state.history.end(), state.history.begin());
        state.historyCount -= 1;
        state.historyCursor -= 1;
    }
    state.history[state.historyCount] = folder;
    state.historyCount += 1;
    state.historyCursor = state.historyCount - 1;
    state.folder = folder;
    state.sourceScroll = 0.0F;
    state.contentScroll = 0.0F;
}

auto CanNavigateEditorUiPreviewAssetBack(
    const EditorUiPreviewAssetBrowserState& state) noexcept -> bool {
    return state.historyCursor > 0;
}

auto CanNavigateEditorUiPreviewAssetForward(
    const EditorUiPreviewAssetBrowserState& state) noexcept -> bool {
    return state.historyCursor + 1 < state.historyCount;
}

void NavigateEditorUiPreviewAssetBack(EditorUiPreviewAssetBrowserState& state) {
    if (!CanNavigateEditorUiPreviewAssetBack(state)) {
        return;
    }
    state.historyCursor -= 1;
    state.folder = state.history[state.historyCursor];
    state.sourceScroll = 0.0F;
    state.contentScroll = 0.0F;
}

void NavigateEditorUiPreviewAssetForward(EditorUiPreviewAssetBrowserState& state) {
    if (!CanNavigateEditorUiPreviewAssetForward(state)) {
        return;
    }
    state.historyCursor += 1;
    state.folder = state.history[state.historyCursor];
    state.sourceScroll = 0.0F;
    state.contentScroll = 0.0F;
}

auto ComputeEditorUiPreviewAssetContentLayout(float availableWidth, float availableHeight,
                                              std::size_t itemCount,
                                              EditorUiPreviewAssetViewMode viewMode,
                                              std::size_t thumbnailSize)
    -> EditorUiPreviewAssetContentLayout {
    availableWidth = std::max(1.0F, availableWidth);
    availableHeight = std::max(0.0F, availableHeight);

    EditorUiPreviewAssetContentLayout layout{};
    if (viewMode == EditorUiPreviewAssetViewMode::List) {
        layout.contentWidth = availableWidth;
        layout.itemWidth = availableWidth;
        layout.itemHeight = kListRowHeight;
        layout.contentHeight = static_cast<float>(itemCount) * kListRowHeight;
        layout.columns = 1;
    } else {
        layout = ComputeGridMetrics(availableWidth, itemCount, thumbnailSize);
    }

    layout.scrollbarVisible = layout.contentHeight > availableHeight;
    if (layout.scrollbarVisible) {
        const float reservedWidth = std::max(1.0F, availableWidth - kScrollbarWidth);
        if (viewMode == EditorUiPreviewAssetViewMode::List) {
            layout.contentWidth = reservedWidth;
            layout.itemWidth = reservedWidth;
        } else {
            layout = ComputeGridMetrics(reservedWidth, itemCount, thumbnailSize);
            layout.scrollbarVisible = true;
        }
    }
    layout.maxScroll = std::max(0.0F, layout.contentHeight - availableHeight);
    return layout;
}

} // namespace duct::editor
