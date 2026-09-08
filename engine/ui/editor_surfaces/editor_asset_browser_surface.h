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

enum class AssetBrowserMenu : std::uint8_t {
    None,
    Filter,
};

enum class AssetBrowserAction : std::uint8_t {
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

struct AssetBrowserUiState {
    float preferredSourcesWidth = 232.0F;
    float sourceScroll = 0.0F;
    float contentScroll = 0.0F;
    bool sourcesOpen = true;
    AssetBrowserMenu openMenu = AssetBrowserMenu::None;
};

struct AssetBrowserCapabilities {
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

struct AssetBrowserFonts {
    ui_theme::UiFontBinding body{};
    ui_theme::UiFontBinding annotation{};
};

struct AssetBrowserStyle {
    dgui::Color canvas = 0;
    dgui::Color browser = 0;
    dgui::Color toolbar = 0;
    dgui::Color raised = 0;
    dgui::Color raisedHover = 0;
    dgui::Color control = 0;
    dgui::Color thumbnail = 0;
    dgui::Color popup = 0;
    dgui::Color border = 0;
    dgui::Color borderStrong = 0;
    dgui::Color divider = 0;
    dgui::Color text = 0;
    dgui::Color textSecondary = 0;
    dgui::Color textMuted = 0;
    dgui::Color accent = 0;
    dgui::Color accentHigh = 0;
    dgui::Color surfaceSelected = 0;
    dgui::Color folder = 0;
    dgui::Color meshStrip = 0;
    dgui::Color prefabStrip = 0;
    dgui::Color materialBase = 0;
    dgui::Color materialMid = 0;
    dgui::Color materialHighlight = 0;
    dgui::Color textureNeutral = 0;
};

struct AssetBrowserDesc {
    dgui::Rect rect{};
    AssetBrowserModel model{};
    AssetBrowserUiState uiState{};
    AssetBrowserFonts fonts{};
    AssetBrowserStyle style{};
    SurfaceAvailability availability{};
    std::string_view feedback{};
    AssetBrowserCapabilities capabilities{};
    dgui::InputState input{};
    bool interactionEnabled = true;
};

struct NavigateAssetBrowserBackIntent {};
struct NavigateAssetBrowserForwardIntent {};

struct NavigateAssetBrowserFolderIntent {
    std::string stableId;
};

struct SetAssetBrowserSearchIntent {
    std::string search;
};

struct SetAssetBrowserFilterIntent {
    AssetBrowserFilter filter = AssetBrowserFilter::All;
};

struct SetAssetBrowserSortIntent {
    AssetBrowserSort sort = AssetBrowserSort::Name;
};

struct SetAssetBrowserViewModeIntent {
    AssetBrowserViewMode viewMode = AssetBrowserViewMode::Grid;
};

struct SetAssetBrowserThumbnailSizeIntent {
    AssetBrowserThumbnailSize thumbnailSize = AssetBrowserThumbnailSize::Medium;
};

struct SetAssetBrowserSourcesOpenIntent {
    bool open = true;
};

struct SetAssetBrowserFolderExpandedIntent {
    std::string stableId;
    bool expanded = false;
};

struct SetAssetBrowserAssetExpandedIntent {
    std::string stableId;
    bool expanded = false;
};

struct SelectAssetBrowserAssetIntent {
    std::string stableId;
};

struct SelectAssetBrowserFolderIntent {
    std::string stableId;
};

struct NewAssetBrowserFolderIntent {
    std::string parentFolderId;
};

struct BeginAssetBrowserFolderRenameIntent {
    std::string stableId;
};

struct SetAssetBrowserFolderRenameDraftIntent {
    std::string name;
};

struct CommitAssetBrowserFolderRenameIntent {};

struct CancelAssetBrowserFolderRenameIntent {};

struct TrashAssetBrowserFolderIntent {
    std::string stableId;
};

struct SetAssetBrowserSourceScrollIntent {
    float offset = 0.0F;
};

struct SetAssetBrowserContentScrollIntent {
    float offset = 0.0F;
};

struct SetAssetBrowserSourcesWidthIntent {
    float width = 0.0F;
};

struct SetAssetBrowserOpenMenuIntent {
    AssetBrowserMenu menu = AssetBrowserMenu::None;
};

struct RequestAssetBrowserActionIntent {
    AssetBrowserAction action = AssetBrowserAction::Import;
};

using AssetBrowserIntent =
    std::variant<NavigateAssetBrowserBackIntent, NavigateAssetBrowserForwardIntent,
                 NavigateAssetBrowserFolderIntent, SetAssetBrowserSearchIntent,
                 SetAssetBrowserFilterIntent, SetAssetBrowserSortIntent,
                 SetAssetBrowserViewModeIntent, SetAssetBrowserThumbnailSizeIntent,
                 SetAssetBrowserSourcesOpenIntent, SetAssetBrowserFolderExpandedIntent,
                 SetAssetBrowserAssetExpandedIntent, SelectAssetBrowserAssetIntent,
                 SelectAssetBrowserFolderIntent, NewAssetBrowserFolderIntent,
                 BeginAssetBrowserFolderRenameIntent,
                 SetAssetBrowserFolderRenameDraftIntent,
                 CommitAssetBrowserFolderRenameIntent,
                 CancelAssetBrowserFolderRenameIntent, TrashAssetBrowserFolderIntent,
                 SetAssetBrowserSourceScrollIntent,
                 SetAssetBrowserContentScrollIntent, SetAssetBrowserSourcesWidthIntent,
                 SetAssetBrowserOpenMenuIntent, RequestAssetBrowserActionIntent>;

struct AssetBrowserResult {
    std::vector<AssetBrowserIntent> intents;
};

[[nodiscard]] auto DrawAssetBrowser(dgui::Canvas& canvas,
                                          const dgui::Context& dguiContext,
                                          const AssetBrowserDesc& desc)
    -> Result<AssetBrowserResult>;

} // namespace duct::editor
