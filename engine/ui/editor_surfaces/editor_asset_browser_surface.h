#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_surfaces/editor_asset_browser_model.h"
#include "engine/ui/editor_surfaces/editor_surface_availability.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace duct::editor {

enum class EditorAssetBrowserMenu : std::uint8_t {
    None,
    Filter,
};

enum class EditorAssetBrowserAction : std::uint8_t {
    Import,
    Refresh,
    Reimport,
    Rename,
    Move,
    Trash,
    Restore,
    NewFolder,
    NewMaterial,
    NewPrefab,
};

struct EditorAssetBrowserUiState {
    float preferredSourcesWidth = 232.0F;
    float sourceScroll = 0.0F;
    float contentScroll = 0.0F;
    bool sourcesOpen = true;
    EditorAssetBrowserMenu openMenu = EditorAssetBrowserMenu::None;
};

struct EditorAssetBrowserCapabilities {
    bool refresh = false;
    bool reimport = false;
    bool renameAssets = false;
    bool moveAssets = false;
    bool trashAssets = false;
    bool restoreAssets = false;
    bool importAssets = true;
    bool createFolder = true;
    bool createMaterial = true;
    bool createPrefab = true;
    bool beginFolderRename = false;
    bool completeFolderRename = false;
};

struct EditorAssetBrowserFonts {
    ui_theme::UiFontBinding body{};
    ui_theme::UiFontBinding annotation{};
};

struct EditorAssetBrowserStyle {
    dgui::DguiColor canvas = 0;
    dgui::DguiColor browser = 0;
    dgui::DguiColor toolbar = 0;
    dgui::DguiColor raised = 0;
    dgui::DguiColor raisedHover = 0;
    dgui::DguiColor control = 0;
    dgui::DguiColor thumbnail = 0;
    dgui::DguiColor popup = 0;
    dgui::DguiColor border = 0;
    dgui::DguiColor borderStrong = 0;
    dgui::DguiColor divider = 0;
    dgui::DguiColor text = 0;
    dgui::DguiColor textSecondary = 0;
    dgui::DguiColor textMuted = 0;
    dgui::DguiColor accent = 0;
    dgui::DguiColor accentHigh = 0;
    dgui::DguiColor surfaceSelected = 0;
    dgui::DguiColor folder = 0;
    dgui::DguiColor meshStrip = 0;
    dgui::DguiColor prefabStrip = 0;
    dgui::DguiColor materialBase = 0;
    dgui::DguiColor materialMid = 0;
    dgui::DguiColor materialHighlight = 0;
    dgui::DguiColor textureNeutral = 0;
};

struct EditorAssetBrowserDesc {
    dgui::DguiRect rect{};
    EditorAssetBrowserModel model{};
    EditorAssetBrowserUiState uiState{};
    EditorAssetBrowserFonts fonts{};
    EditorAssetBrowserStyle style{};
    EditorSurfaceAvailability availability{};
    std::string_view feedback{};
    EditorAssetBrowserCapabilities capabilities{};
    dgui::DguiInputState input{};
    bool interactionEnabled = true;
};

struct EditorNavigateAssetBrowserBackIntent {};
struct EditorNavigateAssetBrowserForwardIntent {};

struct EditorNavigateAssetBrowserFolderIntent {
    std::string stableId;
};

struct EditorSetAssetBrowserSearchIntent {
    std::string search;
};

struct EditorSetAssetBrowserFilterIntent {
    EditorAssetBrowserFilter filter = EditorAssetBrowserFilter::All;
};

struct EditorSetAssetBrowserSortIntent {
    EditorAssetBrowserSort sort = EditorAssetBrowserSort::Name;
};

struct EditorSetAssetBrowserViewModeIntent {
    EditorAssetBrowserViewMode viewMode = EditorAssetBrowserViewMode::Grid;
};

struct EditorSetAssetBrowserThumbnailSizeIntent {
    EditorAssetBrowserThumbnailSize thumbnailSize = EditorAssetBrowserThumbnailSize::Medium;
};

struct EditorSetAssetBrowserSourcesOpenIntent {
    bool open = true;
};

struct EditorSetAssetBrowserFolderExpandedIntent {
    std::string stableId;
    bool expanded = false;
};

struct EditorSetAssetBrowserAssetExpandedIntent {
    std::string stableId;
    bool expanded = false;
};

struct EditorSelectAssetBrowserAssetIntent {
    std::string stableId;
};

struct EditorSelectAssetBrowserFolderIntent {
    std::string stableId;
};

struct EditorNewAssetBrowserFolderIntent {
    std::string parentFolderId;
};

struct EditorBeginAssetBrowserFolderRenameIntent {
    std::string stableId;
};

struct EditorSetAssetBrowserFolderRenameDraftIntent {
    std::string name;
};

struct EditorCommitAssetBrowserFolderRenameIntent {};

struct EditorCancelAssetBrowserFolderRenameIntent {};

struct EditorTrashAssetBrowserFolderIntent {
    std::string stableId;
};

struct EditorSetAssetBrowserSourceScrollIntent {
    float offset = 0.0F;
};

struct EditorSetAssetBrowserContentScrollIntent {
    float offset = 0.0F;
};

struct EditorSetAssetBrowserSourcesWidthIntent {
    float width = 0.0F;
};

struct EditorSetAssetBrowserOpenMenuIntent {
    EditorAssetBrowserMenu menu = EditorAssetBrowserMenu::None;
};

struct EditorRequestAssetBrowserActionIntent {
    EditorAssetBrowserAction action = EditorAssetBrowserAction::Import;
};

using EditorAssetBrowserIntent =
    std::variant<EditorNavigateAssetBrowserBackIntent, EditorNavigateAssetBrowserForwardIntent,
                 EditorNavigateAssetBrowserFolderIntent, EditorSetAssetBrowserSearchIntent,
                 EditorSetAssetBrowserFilterIntent, EditorSetAssetBrowserSortIntent,
                 EditorSetAssetBrowserViewModeIntent, EditorSetAssetBrowserThumbnailSizeIntent,
                 EditorSetAssetBrowserSourcesOpenIntent, EditorSetAssetBrowserFolderExpandedIntent,
                 EditorSetAssetBrowserAssetExpandedIntent, EditorSelectAssetBrowserAssetIntent,
                 EditorSelectAssetBrowserFolderIntent, EditorNewAssetBrowserFolderIntent,
                 EditorBeginAssetBrowserFolderRenameIntent,
                 EditorSetAssetBrowserFolderRenameDraftIntent,
                 EditorCommitAssetBrowserFolderRenameIntent,
                 EditorCancelAssetBrowserFolderRenameIntent, EditorTrashAssetBrowserFolderIntent,
                 EditorSetAssetBrowserSourceScrollIntent,
                 EditorSetAssetBrowserContentScrollIntent, EditorSetAssetBrowserSourcesWidthIntent,
                 EditorSetAssetBrowserOpenMenuIntent, EditorRequestAssetBrowserActionIntent>;

struct EditorAssetBrowserResult {
    std::vector<EditorAssetBrowserIntent> intents;
};

[[nodiscard]] auto DrawEditorAssetBrowser(dgui::DguiCanvas& canvas,
                                          const dgui::DguiContext& dguiContext,
                                          const EditorAssetBrowserDesc& desc)
    -> Result<EditorAssetBrowserResult>;

} // namespace duct::editor
