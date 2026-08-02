#include "editor_ui_preview_asset_browser.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <string_view>
#include <utility>
#include <variant>

namespace duct::editor {

namespace {

struct AssetFolderDescriptor {
    std::string_view stableId;
    std::string_view label;
    std::size_t parent = kEditorAssetBrowserNoFolder;
    std::size_t depth = 0;
    bool hasChildren = false;
};

constexpr std::array kAssetFolders{
    AssetFolderDescriptor{"preview.folder.favorites", "Favorites", kEditorAssetBrowserNoFolder, 0,
                          false},
    AssetFolderDescriptor{"preview.folder.content", "Content", kEditorAssetBrowserNoFolder, 0,
                          true},
    AssetFolderDescriptor{"preview.folder.environment", "Environment", 1, 1, true},
    AssetFolderDescriptor{"preview.folder.test-chamber", "TestChamber", 2, 2, false},
    AssetFolderDescriptor{"preview.folder.materials", "Materials", 1, 1, false},
    AssetFolderDescriptor{"preview.folder.meshes", "Meshes", 1, 1, false},
    AssetFolderDescriptor{"preview.folder.textures", "Textures", 1, 1, false},
    AssetFolderDescriptor{"preview.folder.blueprints", "Blueprints", 1, 1, false},
    AssetFolderDescriptor{"preview.folder.props", "Props", 1, 1, false},
    AssetFolderDescriptor{"preview.folder.ui", "UI", 1, 1, false},
    AssetFolderDescriptor{"preview.folder.recent", "Recent", kEditorAssetBrowserNoFolder, 0, false},
};

constexpr std::array<EditorAssetBrowserAssetModel, kEditorUiPreviewAssetCount> kPreviewAssets{
    EditorAssetBrowserAssetModel{
        "preview.asset.sm-wall-panel-a01", "SM_WallPanel_A01", "Static Mesh", ".mesh", "1.8 MB",
        "Today 10:42", ui_theme::EditorIconRole::EditorMesh, EditorAssetBrowserPreviewKind::Mesh},
    EditorAssetBrowserAssetModel{
        "preview.asset.sm-wall-panel-a02", "SM_WallPanel_A02", "Static Mesh", ".mesh", "1.7 MB",
        "Today 10:38", ui_theme::EditorIconRole::EditorMesh, EditorAssetBrowserPreviewKind::Mesh},
    EditorAssetBrowserAssetModel{
        "preview.asset.sm-floor-plate-01", "SM_Floor_Plate_01", "Static Mesh", ".mesh", "2.1 MB",
        "Yesterday", ui_theme::EditorIconRole::EditorMesh, EditorAssetBrowserPreviewKind::Mesh},
    EditorAssetBrowserAssetModel{
        "preview.asset.sm-ceiling-duct-01", "SM_Ceiling_Duct_01", "Static Mesh", ".mesh", "2.6 MB",
        "Yesterday", ui_theme::EditorIconRole::EditorMesh, EditorAssetBrowserPreviewKind::Mesh},
    EditorAssetBrowserAssetModel{"preview.asset.sm-column-01", "SM_Column_01", "Static Mesh",
                                 ".mesh", "980 KB", "Jul 28", ui_theme::EditorIconRole::EditorMesh,
                                 EditorAssetBrowserPreviewKind::Mesh},
    EditorAssetBrowserAssetModel{
        "preview.asset.sm-pipe-bundle-01", "SM_Pipe_Bundle_01", "Static Mesh", ".mesh", "3.4 MB",
        "Jul 28", ui_theme::EditorIconRole::EditorMesh, EditorAssetBrowserPreviewKind::Mesh},
    EditorAssetBrowserAssetModel{"preview.asset.pr-duct-module-01", "PR_Duct_Module_01", "Prefab",
                                 ".prefab", "84 KB", "Today 11:04",
                                 ui_theme::EditorIconRole::EditorPrefab,
                                 EditorAssetBrowserPreviewKind::Prefab},
    EditorAssetBrowserAssetModel{
        "preview.asset.pr-catwalk-01", "PR_Catwalk_01", "Prefab", ".prefab", "72 KB", "Today 09:26",
        ui_theme::EditorIconRole::EditorPrefab, EditorAssetBrowserPreviewKind::Prefab},
    EditorAssetBrowserAssetModel{"preview.asset.m-metal-gunmetal", "M_Metal_Gunmetal", "Material",
                                 ".material", "32 KB", "Jul 27",
                                 ui_theme::EditorIconRole::EditorMaterialTool,
                                 EditorAssetBrowserPreviewKind::Material},
    EditorAssetBrowserAssetModel{
        "preview.asset.m-metal-worn", "M_Metal_Worn", "Material", ".material", "36 KB", "Jul 27",
        ui_theme::EditorIconRole::EditorMaterialTool, EditorAssetBrowserPreviewKind::Material},
    EditorAssetBrowserAssetModel{
        "preview.asset.t-dirt-grunge", "T_Dirt_Grunge", "Texture", ".texture", "4.0 MB", "Jul 26",
        ui_theme::EditorIconRole::EditorShading, EditorAssetBrowserPreviewKind::Texture},
    EditorAssetBrowserAssetModel{
        "preview.asset.t-emissive-orange", "T_Emissive_Orange", "Texture", ".texture", "2.0 MB",
        "Jul 26", ui_theme::EditorIconRole::EditorShading, EditorAssetBrowserPreviewKind::Texture},
};

[[nodiscard]] auto AssetMatchesFolder(std::size_t assetIndex, std::size_t folder) noexcept -> bool {
    const auto kind = kPreviewAssets[assetIndex].preview;
    switch (folder) {
    case 0:
        return assetIndex == 6 || assetIndex == 8 || assetIndex == 11;
    case 4:
        return kind == EditorAssetBrowserPreviewKind::Material;
    case 5:
        return kind == EditorAssetBrowserPreviewKind::Mesh;
    case 6:
        return kind == EditorAssetBrowserPreviewKind::Texture;
    case 8:
        return kind == EditorAssetBrowserPreviewKind::Prefab;
    case 9:
        return false;
    case 10:
        return assetIndex >= 6;
    default:
        return true;
    }
}

[[nodiscard]] auto FolderIndex(std::string_view stableId) -> std::size_t {
    const auto found =
        std::find_if(kAssetFolders.begin(), kAssetFolders.end(),
                     [&](const auto& folder) { return folder.stableId == stableId; });
    return found == kAssetFolders.end()
               ? kEditorAssetBrowserNoFolder
               : static_cast<std::size_t>(std::distance(kAssetFolders.begin(), found));
}

[[nodiscard]] auto AssetIndex(std::string_view stableId) -> std::size_t {
    const auto found = std::find_if(kPreviewAssets.begin(), kPreviewAssets.end(),
                                    [&](const auto& asset) { return asset.stableId == stableId; });
    return found == kPreviewAssets.end()
               ? kEditorUiPreviewAssetCount
               : static_cast<std::size_t>(std::distance(kPreviewAssets.begin(), found));
}

[[nodiscard]] constexpr auto IsValidMenu(EditorAssetBrowserMenu menu) noexcept -> bool {
    return static_cast<std::size_t>(menu) <= static_cast<std::size_t>(EditorAssetBrowserMenu::Sort);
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
    state.uiState.sourceScroll = 0.0F;
    state.uiState.contentScroll = 0.0F;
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
    state.uiState.sourceScroll = 0.0F;
    state.uiState.contentScroll = 0.0F;
}

void NavigateEditorUiPreviewAssetForward(EditorUiPreviewAssetBrowserState& state) {
    if (!CanNavigateEditorUiPreviewAssetForward(state)) {
        return;
    }
    state.historyCursor += 1;
    state.folder = state.history[state.historyCursor];
    state.uiState.sourceScroll = 0.0F;
    state.uiState.contentScroll = 0.0F;
}

auto EditorUiPreviewAssetBrowserFrameModel::Model(
    const EditorUiPreviewAssetBrowserState& state) const -> EditorAssetBrowserModel {
    return {
        .folders = folders,
        .assets = std::span<const EditorAssetBrowserAssetModel>{assets.data(), assetCount},
        .currentFolderId = kAssetFolders[state.folder].stableId,
        .selectedAssetId = state.selectedAsset < kPreviewAssets.size()
                               ? kPreviewAssets[state.selectedAsset].stableId
                               : std::string_view{},
        .search = state.search,
        .viewMode = state.viewMode,
        .filter = state.filter,
        .sort = state.sort,
        .thumbnailSize = state.thumbnailSize,
        .canNavigateBack = CanNavigateEditorUiPreviewAssetBack(state),
        .canNavigateForward = CanNavigateEditorUiPreviewAssetForward(state),
    };
}

auto BuildEditorUiPreviewAssetBrowserFrameModel(const EditorUiPreviewAssetBrowserState& state)
    -> Result<EditorUiPreviewAssetBrowserFrameModel> {
    if (state.folder >= kAssetFolders.size() || state.historyCount == 0 ||
        state.historyCount > state.history.size() || state.historyCursor >= state.historyCount ||
        state.history[state.historyCursor] != state.folder) {
        return Result<EditorUiPreviewAssetBrowserFrameModel>::Err(
            ErrorCode::InvalidState, "Asset browser preview navigation state is invalid",
            ErrorSubsystem::Editor);
    }
    EditorUiPreviewAssetBrowserFrameModel frame{};
    for (std::size_t index = 0; index < kAssetFolders.size(); ++index) {
        const auto& folder = kAssetFolders[index];
        frame.folders[index] = {
            .stableId = folder.stableId,
            .label = folder.label,
            .parentIndex = folder.parent,
            .depth = folder.depth,
            .expandable = folder.hasChildren,
            .expanded = folder.hasChildren && state.folderExpanded[index],
        };
    }
    for (std::size_t index = 0; index < kPreviewAssets.size(); ++index) {
        if (AssetMatchesFolder(index, state.folder)) {
            frame.assets[frame.assetCount++] = kPreviewAssets[index];
        }
    }
    auto valid = ValidateEditorAssetBrowserModel(frame.Model(state));
    if (valid.IsErr()) {
        return Result<EditorUiPreviewAssetBrowserFrameModel>::Err(std::move(valid).TakeError());
    }
    return Result<EditorUiPreviewAssetBrowserFrameModel>::Ok(std::move(frame));
}

auto ApplyEditorUiPreviewAssetBrowserResult(EditorUiPreviewAssetBrowserState& state,
                                            const EditorAssetBrowserResult& result)
    -> Result<void> {
    auto next = state;
    for (const auto& intent : result.intents) {
        if (std::holds_alternative<EditorNavigateAssetBrowserBackIntent>(intent)) {
            NavigateEditorUiPreviewAssetBack(next);
        } else if (std::holds_alternative<EditorNavigateAssetBrowserForwardIntent>(intent)) {
            NavigateEditorUiPreviewAssetForward(next);
        } else if (const auto* navigate =
                       std::get_if<EditorNavigateAssetBrowserFolderIntent>(&intent)) {
            const auto folder = FolderIndex(navigate->stableId);
            if (folder == kEditorAssetBrowserNoFolder) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Asset browser returned an unknown folder intent",
                                         ErrorSubsystem::Editor);
            }
            NavigateEditorUiPreviewAssetFolder(next, folder);
        } else if (const auto* search = std::get_if<EditorSetAssetBrowserSearchIntent>(&intent)) {
            next.search = search->search;
            next.uiState.contentScroll = 0.0F;
        } else if (const auto* filter = std::get_if<EditorSetAssetBrowserFilterIntent>(&intent)) {
            if (static_cast<std::size_t>(filter->filter) >
                static_cast<std::size_t>(EditorAssetBrowserFilter::Texture)) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Asset browser returned an invalid filter intent",
                                         ErrorSubsystem::Editor);
            }
            next.filter = filter->filter;
            next.uiState.contentScroll = 0.0F;
        } else if (const auto* sort = std::get_if<EditorSetAssetBrowserSortIntent>(&intent)) {
            if (static_cast<std::size_t>(sort->sort) >
                static_cast<std::size_t>(EditorAssetBrowserSort::Type)) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Asset browser returned an invalid sort intent",
                                         ErrorSubsystem::Editor);
            }
            next.sort = sort->sort;
        } else if (const auto* view = std::get_if<EditorSetAssetBrowserViewModeIntent>(&intent)) {
            if (static_cast<std::size_t>(view->viewMode) >
                static_cast<std::size_t>(EditorAssetBrowserViewMode::List)) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Asset browser returned an invalid view intent",
                                         ErrorSubsystem::Editor);
            }
            next.viewMode = view->viewMode;
            next.uiState.contentScroll = 0.0F;
        } else if (const auto* thumbnail =
                       std::get_if<EditorSetAssetBrowserThumbnailSizeIntent>(&intent)) {
            if (static_cast<std::size_t>(thumbnail->thumbnailSize) >
                static_cast<std::size_t>(EditorAssetBrowserThumbnailSize::Large)) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Asset browser returned an invalid thumbnail-size intent",
                                         ErrorSubsystem::Editor);
            }
            next.thumbnailSize = thumbnail->thumbnailSize;
            next.uiState.contentScroll = 0.0F;
        } else if (const auto* open =
                       std::get_if<EditorSetAssetBrowserSourcesOpenIntent>(&intent)) {
            next.uiState.sourcesOpen = open->open;
            next.uiState.sourceScroll = 0.0F;
        } else if (const auto* expanded =
                       std::get_if<EditorSetAssetBrowserFolderExpandedIntent>(&intent)) {
            const auto folder = FolderIndex(expanded->stableId);
            if (folder == kEditorAssetBrowserNoFolder || !kAssetFolders[folder].hasChildren) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Asset browser returned an invalid folder-expansion intent",
                    ErrorSubsystem::Editor);
            }
            next.folderExpanded[folder] = expanded->expanded;
        } else if (const auto* selected =
                       std::get_if<EditorSelectAssetBrowserAssetIntent>(&intent)) {
            const auto asset = AssetIndex(selected->stableId);
            if (asset == kEditorUiPreviewAssetCount) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Asset browser returned an unknown asset intent",
                                         ErrorSubsystem::Editor);
            }
            next.selectedAsset = asset;
            next.actionStatus.clear();
        } else if (const auto* sourceScroll =
                       std::get_if<EditorSetAssetBrowserSourceScrollIntent>(&intent)) {
            if (!std::isfinite(sourceScroll->offset) || sourceScroll->offset < 0.0F) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Asset browser returned an invalid source scroll intent",
                                         ErrorSubsystem::Editor);
            }
            next.uiState.sourceScroll = sourceScroll->offset;
        } else if (const auto* contentScroll =
                       std::get_if<EditorSetAssetBrowserContentScrollIntent>(&intent)) {
            if (!std::isfinite(contentScroll->offset) || contentScroll->offset < 0.0F) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Asset browser returned an invalid content scroll intent",
                                         ErrorSubsystem::Editor);
            }
            next.uiState.contentScroll = contentScroll->offset;
        } else if (const auto* width =
                       std::get_if<EditorSetAssetBrowserSourcesWidthIntent>(&intent)) {
            if (!std::isfinite(width->width) || width->width < 0.0F) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Asset browser returned an invalid source width intent",
                                         ErrorSubsystem::Editor);
            }
            next.uiState.preferredSourcesWidth = width->width;
        } else if (const auto* menu = std::get_if<EditorSetAssetBrowserOpenMenuIntent>(&intent)) {
            if (!IsValidMenu(menu->menu)) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Asset browser returned an invalid menu intent",
                                         ErrorSubsystem::Editor);
            }
            next.uiState.openMenu = menu->menu;
        } else if (const auto* action =
                       std::get_if<EditorRequestAssetBrowserActionIntent>(&intent)) {
            switch (action->action) {
            case EditorAssetBrowserAction::Import:
                next.actionStatus = "Import dialog requested";
                break;
            case EditorAssetBrowserAction::NewFolder:
                next.actionStatus = "New Folder requested";
                break;
            case EditorAssetBrowserAction::NewMaterial:
                next.actionStatus = "New Material requested";
                break;
            case EditorAssetBrowserAction::NewPrefab:
                next.actionStatus = "New Prefab requested";
                break;
            default:
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Asset browser returned an invalid action intent",
                                         ErrorSubsystem::Editor);
            }
        }
    }
    state = std::move(next);
    return Result<void>::Ok();
}

} // namespace duct::editor
