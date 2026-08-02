#include "editor_ui_preview_asset_browser.h"

#include <algorithm>

namespace duct::editor {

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

auto CanNavigateEditorUiPreviewAssetBack(const EditorUiPreviewAssetBrowserState& state) noexcept
    -> bool {
    return state.historyCursor > 0;
}

auto CanNavigateEditorUiPreviewAssetForward(const EditorUiPreviewAssetBrowserState& state) noexcept
    -> bool {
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

} // namespace duct::editor
