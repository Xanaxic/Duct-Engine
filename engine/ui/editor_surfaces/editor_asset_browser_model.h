#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "editor_asset_drag_payload.h"
#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"
#include <optional>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace duct::editor::asset_browser {

inline constexpr std::size_t kNoFolder = std::numeric_limits<std::size_t>::max();

enum class ViewMode : std::uint8_t {
    Grid,
    List,
};

enum class Filter : std::uint8_t {
    All,
    StaticMesh,
    Scene,
    Material,
    Texture,
};

enum class Sort : std::uint8_t {
    Name,
    Type,
};

enum class ThumbnailSize : std::uint8_t {
    Small,
    Medium,
    Large,
};

enum class PreviewKind : std::uint8_t {
    Mesh,
    Prefab,
    Material,
    Texture,
    Scene,
    Generic,
};

/// Presentation that started a rename; the native text field follows it while the other
/// presentation mirrors the draft.
enum class RenamePresentation : std::uint8_t {
    Sources,
    Content,
};

struct FolderModel {
    std::string_view stableId{};
    std::string_view label{};
    std::size_t parentIndex = kNoFolder;
    std::size_t depth = 0;
    bool expandable = false;
    bool expanded = false;
    bool contentFolder = true;
};

enum class ThumbnailState : std::uint8_t { Pending, Ready, Unavailable };

struct Thumbnail {
    ui_runtime::UiTextureHandle texture{};
    dgui::UvRect uv{};
    float aspectRatio = 1.0F;
    ThumbnailState state = ThumbnailState::Unavailable;
};

struct AssetModel {
    std::string_view stableId{};
    std::string_view parentStableId{};
    std::string_view parentFolderId{};
    std::string_view folderRelativePath{};
    std::string_view label{};
    std::string_view type{};
    std::string_view extension{};
    std::string_view size{};
    std::string_view modified{};
    std::string_view status{};
    std::string_view sourcePath{};
    std::string_view diagnostic{};
    std::string_view displayLocation{};
    bool sceneOwnedName = false;
    std::size_t childCount = 0;
    bool expanded = false;
    bool sourceAvailable = false;
    bool trashed = false;
    std::optional<AssetDragPayload> dragPayload{};
    ui_theme::EditorIconRole icon = ui_theme::EditorIconRole::EditorMesh;
    PreviewKind preview = PreviewKind::Mesh;
    Thumbnail thumbnail{};
};

// The caller owns all business state and borrowed strings. `assets` is the catalog copy for this
// frame; content and source-tree rows are queries over that span.
struct Model {
    std::span<const FolderModel> folders{};
    std::span<const AssetModel> assets{};
    std::string_view currentFolderId{};
    std::string_view selectedAssetId{};
    std::string_view selectedFolderId{};
    std::string_view editingItemId{};
    std::string_view editingItemName{};
    bool editingItemFocus = false;
    RenamePresentation editingItemPresentation = RenamePresentation::Content;
    std::string_view search{};
    ViewMode viewMode = ViewMode::Grid;
    Filter filter = Filter::All;
    Sort sort = Sort::Name;
    ThumbnailSize thumbnailSize = ThumbnailSize::Medium;
    bool canNavigateBack = false;
    bool canNavigateForward = false;
};

inline constexpr float kCardPreviewInset = 4.0F;
inline constexpr float kCardFooterHeight = 36.0F;

struct ContentLayout {
    bool scrollbarVisible = false;
    float contentWidth = 0.0F;
    float itemWidth = 0.0F;
    float itemHeight = 0.0F;
    float contentHeight = 0.0F;
    float maxScroll = 0.0F;
    std::size_t columns = 1;
    std::vector<float> gridRowTop{};
};

struct SourceLayout {
    bool scrollbarVisible = false;
    float rowWidth = 0.0F;
    float contentHeight = 0.0F;
    float maxScroll = 0.0F;
};

struct ToolbarLayout {
    bool compact = false;
    dgui::Rect search{};
    dgui::Rect filter{};
    dgui::Rect sort{};
    dgui::Rect grid{};
    dgui::Rect list{};
    dgui::Rect size{};
};

struct SplitLayout {
    float maximumSourcesWidth = 0.0F;
    float effectiveSourcesWidth = 0.0F;
    float sourcesWidth = 0.0F;
    float contentWidth = 0.0F;
};

[[nodiscard]] auto FolderIsCurrentOrDescendant(std::string_view folderId,
                                               std::string_view currentFolderId) noexcept -> bool;
[[nodiscard]] auto AssetFolderNeedsReveal(std::string_view parentFolderId,
                                          std::string_view currentFolderId, bool idleQuery) noexcept
    -> bool;
[[nodiscard]] auto AssetIsSelectable(bool trashed, std::string_view parentFolderId,
                                     std::string_view currentFolderId) noexcept -> bool;
[[nodiscard]] auto FindFolder(const Model& model, std::string_view stableId) noexcept
    -> const FolderModel*;
[[nodiscard]] auto FindAsset(const Model& model, std::string_view stableId) noexcept
    -> const AssetModel*;
[[nodiscard]] auto AssetVisibleInContent(const Model& model, const AssetModel& asset) noexcept
    -> bool;
[[nodiscard]] auto FolderShowsLocationChrome(const Model& model, std::string_view folderId) noexcept
    -> bool;
[[nodiscard]] auto FolderShowsSelectionChrome(const Model& model,
                                              std::string_view folderId) noexcept -> bool;
[[nodiscard]] auto RenamePresentationForAsset(const Model& model, std::string_view stableId)
    -> RenamePresentation;
[[nodiscard]] auto RenamePresentationForFolder(const Model& model, std::string_view stableId)
    -> RenamePresentation;
[[nodiscard]] auto AssetAllowsInlineRename(const AssetModel& asset) noexcept -> bool;
[[nodiscard]] auto BeginRenameEnabled(const Model& model) noexcept -> bool;

[[nodiscard]] auto ValidateModel(const Model& model) -> Result<void>;
[[nodiscard]] auto AssetMatchesFilter(const AssetModel& asset, Filter filter) noexcept -> bool;
[[nodiscard]] auto AssetMatchesQuery(const AssetModel& asset, Filter filter,
                                     std::string_view search) -> bool;
// Precondition: model has passed ValidateModel.
[[nodiscard]] auto ProjectFolders(const Model& model) -> std::vector<std::size_t>;
[[nodiscard]] auto ProjectAssets(const Model& model) -> std::vector<std::size_t>;
[[nodiscard]] auto ProjectChildFolders(const Model& model) -> std::vector<std::size_t>;
[[nodiscard]] auto ProjectSourceTreeAssets(const Model& model, std::string_view folderId)
    -> std::vector<std::size_t>;
using ChildAssetIndex = std::unordered_map<std::string_view, std::vector<std::size_t>>;
// Keys borrow parentStableId storage from model and remain valid for its lifetime.
[[nodiscard]] auto GroupChildAssets(const Model& model) -> ChildAssetIndex;

/// The rename editor starts in the presentation that owns the edit. If that presentation is not
/// showing the item this frame, the other presentation takes the editor instead of leaving a
/// draft nobody can type into.
[[nodiscard]] auto RenameEditorStartsHere(const Model& model, RenamePresentation presentation,
                                          bool itemVisibleInOtherPresentation) noexcept -> bool;

[[nodiscard]] auto ComputeContentLayout(float availableWidth, float availableHeight,
                                        std::size_t itemCount, ViewMode viewMode,
                                        ThumbnailSize thumbnailSize,
                                        ui_runtime::LayoutScale uiScale) -> Result<ContentLayout>;
[[nodiscard]] auto ComputeSourceLayout(float availableWidth, float availableHeight,
                                       std::size_t visibleFolderCount,
                                       ui_runtime::LayoutScale uiScale) -> Result<SourceLayout>;
[[nodiscard]] auto ComputeToolbarLayout(const dgui::Rect& toolbar, ui_runtime::LayoutScale uiScale)
    -> Result<ToolbarLayout>;
struct BreadcrumbCollapse {
    // [hiddenBegin, hiddenEnd) is replaced by one "…" segment; an empty range means no collapse.
    std::size_t hiddenBegin = 0;
    std::size_t hiddenEnd = 0;
};
[[nodiscard]] auto CollapseBreadcrumb(std::span<const float> segmentWidths, float separatorWidth,
                                      float ellipsisWidth, float availableWidth) noexcept
    -> BreadcrumbCollapse;
[[nodiscard]] auto ComputeSplitLayout(float bodyWidth, float preferredSourcesWidth,
                                      bool sourcesOpen, ui_runtime::LayoutScale uiScale)
    -> Result<SplitLayout>;

} // namespace duct::editor::asset_browser
