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

namespace duct::editor::asset_browser {

enum class Menu : std::uint8_t {
    None,
    Filter,
};

enum class ContextMenuKind : std::uint8_t {
    None,
    Asset,
    Folder,
    Content,
};

struct ContextMenuSession {
    ContextMenuKind kind = ContextMenuKind::None;
    RenamePresentation presentation = RenamePresentation::Content;
    std::string targetId{};
};

enum class Action : std::uint8_t {
    Import,
    Refresh,
    Reimport,
    Rename,
    Move,
    Trash,
    Restore,
    NewFolder,
};

struct UiState {
    float preferredSourcesWidth = 232.0F;
    float sourceScroll = 0.0F;
    float contentScroll = 0.0F;
    bool sourcesOpen = true;
    Menu openMenu = Menu::None;
    ContextMenuSession contextMenu{};
};

struct Capabilities {
    bool refresh = false;
    bool reimport = false;
    bool moveAssets = false;
    bool trashAssets = false;
    bool restoreAssets = false;
    bool importAssets = true;
    bool createFolder = true;
    bool beginRename = false;
    bool completeRename = false;
};

struct Fonts {
    ui_theme::FontBinding body{};
    ui_theme::FontBinding annotation{};
};

struct Style {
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

struct Desc {
    dgui::Rect rect{};
    Model model{};
    UiState uiState{};
    Fonts fonts{};
    Style style{};
    SurfaceAvailability availability{};
    std::string_view feedback{};
    Capabilities capabilities{};
    dgui::InputState input{};
    bool interactionEnabled = true;
};

struct NavigateBackIntent {};
struct NavigateForwardIntent {};

struct NavigateFolderIntent {
    std::string stableId;
};

struct SetSearchIntent {
    std::string search;
};

struct SetFilterIntent {
    Filter filter = Filter::All;
};

struct SetSortIntent {
    Sort sort = Sort::Name;
};

struct SetViewModeIntent {
    ViewMode viewMode = ViewMode::Grid;
};

struct SetThumbnailSizeIntent {
    ThumbnailSize thumbnailSize = ThumbnailSize::Medium;
};

struct SetSourcesOpenIntent {
    bool open = true;
};

struct SetFolderExpandedIntent {
    std::string stableId;
    bool expanded = false;
};

struct SetAssetExpandedIntent {
    std::string stableId;
    bool expanded = false;
};

struct SelectAssetIntent {
    std::string stableId;
};

struct SelectFolderIntent {
    std::string stableId;
};

struct NewFolderIntent {
    std::string parentFolderId;
};

struct BeginRenameIntent {
    std::string stableId;
    RenamePresentation presentation = RenamePresentation::Content;
};

struct SetRenameDraftIntent {
    std::string name;
};

struct CommitRenameIntent {};

struct CancelRenameIntent {};

struct TrashFolderIntent {
    std::string stableId;
};

struct SetSourceScrollIntent {
    float offset = 0.0F;
};

struct SetContentScrollIntent {
    float offset = 0.0F;
};

struct SetSourcesWidthIntent {
    float width = 0.0F;
};

struct SetOpenMenuIntent {
    Menu menu = Menu::None;
};

struct SetContextMenuIntent {
    ContextMenuSession session{};
};

struct RequestActionIntent {
    Action action = Action::Import;
};

using Intent =
    std::variant<NavigateBackIntent, NavigateForwardIntent, NavigateFolderIntent, SetSearchIntent,
                 SetFilterIntent, SetSortIntent, SetViewModeIntent, SetThumbnailSizeIntent,
                 SetSourcesOpenIntent, SetFolderExpandedIntent, SetAssetExpandedIntent,
                 SelectAssetIntent, SelectFolderIntent, NewFolderIntent, BeginRenameIntent,
                 SetRenameDraftIntent, CommitRenameIntent, CancelRenameIntent, TrashFolderIntent,
                 SetSourceScrollIntent, SetContentScrollIntent, SetSourcesWidthIntent,
                 SetOpenMenuIntent, SetContextMenuIntent, RequestActionIntent>;

// Visitors must static_assert this for any new alternative.
template <typename> inline constexpr bool kUnhandledIntent = false;

struct DrawResult {
    std::vector<Intent> intents;
};

[[nodiscard]] auto Draw(dgui::Canvas& canvas, const dgui::Context& dguiContext, const Desc& desc)
    -> Result<DrawResult>;

} // namespace duct::editor::asset_browser
