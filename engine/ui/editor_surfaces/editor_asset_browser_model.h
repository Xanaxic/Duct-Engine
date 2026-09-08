#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "editor_asset_drag_payload.h"
#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"
#include <optional>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string_view>
#include <vector>

namespace duct::editor {

inline constexpr std::size_t kAssetBrowserNoFolder = std::numeric_limits<std::size_t>::max();

enum class AssetBrowserViewMode : std::uint8_t {
    Grid,
    List,
};

enum class AssetBrowserFilter : std::uint8_t {
    All,
    StaticMesh,
    Scene,
    Material,
    Texture,
};

enum class AssetBrowserSort : std::uint8_t {
    Name,
    Type,
};

enum class AssetBrowserThumbnailSize : std::uint8_t {
    Small,
    Medium,
    Large,
};

enum class AssetBrowserPreviewKind : std::uint8_t {
    Mesh,
    Prefab,
    Material,
    Texture,
    Scene,
    Generic,
};

struct AssetBrowserFolderModel {
    std::string_view stableId{};
    std::string_view label{};
    std::size_t parentIndex = kAssetBrowserNoFolder;
    std::size_t depth = 0;
    bool expandable = false;
    bool expanded = false;
    bool contentFolder = true;
};

struct AssetBrowserAssetModel {
    std::string_view stableId{};
    std::string_view parentStableId{};
    std::string_view folderRelativePath{};
    std::string_view label{};
    std::string_view type{};
    std::string_view extension{};
    std::string_view size{};
    std::string_view modified{};
    std::string_view status{};
    std::string_view sourcePath{};
    std::string_view diagnostic{};
    std::size_t childCount = 0;
    bool expanded = false;
    bool sourceAvailable = false;
    bool trashed = false;
    std::optional<AssetDragPayload> dragPayload{};
    ui_theme::EditorIconRole icon = ui_theme::EditorIconRole::EditorMesh;
    AssetBrowserPreviewKind preview = AssetBrowserPreviewKind::Mesh;
};

// The caller owns all business state and borrowed strings. Assets are the candidates supplied by
// the active folder owner; this model only projects editor presentation state over that span.
struct AssetBrowserModel {
    std::span<const AssetBrowserFolderModel> folders{};
    std::span<const AssetBrowserAssetModel> assets{};
    std::string_view currentFolderId{};
    std::string_view selectedAssetId{};
    std::string_view selectedFolderId{};
    std::string_view editingFolderId{};
    std::string_view editingFolderName{};
    bool editingFolderFocus = false;
    std::string_view search{};
    AssetBrowserViewMode viewMode = AssetBrowserViewMode::Grid;
    AssetBrowserFilter filter = AssetBrowserFilter::All;
    AssetBrowserSort sort = AssetBrowserSort::Name;
    AssetBrowserThumbnailSize thumbnailSize = AssetBrowserThumbnailSize::Medium;
    bool canNavigateBack = false;
    bool canNavigateForward = false;
};

struct AssetBrowserContentLayout {
    bool scrollbarVisible = false;
    float contentWidth = 0.0F;
    float itemWidth = 0.0F;
    float itemHeight = 0.0F;
    float contentHeight = 0.0F;
    float maxScroll = 0.0F;
    std::size_t columns = 1;
};

struct AssetBrowserSourceLayout {
    bool scrollbarVisible = false;
    float rowWidth = 0.0F;
    float contentHeight = 0.0F;
    float maxScroll = 0.0F;
};

struct AssetBrowserToolbarLayout {
    bool compact = false;
    dgui::Rect search{};
    dgui::Rect filter{};
    dgui::Rect sort{};
    dgui::Rect grid{};
    dgui::Rect list{};
    dgui::Rect size{};
};

struct AssetBrowserSplitLayout {
    float maximumSourcesWidth = 0.0F;
    float effectiveSourcesWidth = 0.0F;
    float sourcesWidth = 0.0F;
    float contentWidth = 0.0F;
};

[[nodiscard]] auto ValidateAssetBrowserModel(const AssetBrowserModel& model)
    -> Result<void>;
[[nodiscard]] auto ProjectAssetBrowserFolders(const AssetBrowserModel& model)
    -> Result<std::vector<std::size_t>>;
[[nodiscard]] auto ProjectAssetBrowserAssets(const AssetBrowserModel& model)
    -> Result<std::vector<std::size_t>>;
[[nodiscard]] auto ProjectAssetBrowserChildFolders(const AssetBrowserModel& model)
    -> Result<std::vector<std::size_t>>;

[[nodiscard]] auto ComputeAssetBrowserContentLayout(
    float availableWidth, float availableHeight, std::size_t itemCount,
    AssetBrowserViewMode viewMode, AssetBrowserThumbnailSize thumbnailSize,
    ui_runtime::UiLayoutScale uiScale) -> Result<AssetBrowserContentLayout>;
[[nodiscard]] auto ComputeAssetBrowserSourceLayout(float availableWidth,
                                                         float availableHeight,
                                                         std::size_t visibleFolderCount,
                                                         ui_runtime::UiLayoutScale uiScale)
    -> Result<AssetBrowserSourceLayout>;
[[nodiscard]] auto ComputeAssetBrowserToolbarLayout(const dgui::Rect& toolbar,
                                                          ui_runtime::UiLayoutScale uiScale)
    -> Result<AssetBrowserToolbarLayout>;
[[nodiscard]] auto
ComputeAssetBrowserSplitLayout(float bodyWidth, float preferredSourcesWidth, bool sourcesOpen,
                                     ui_runtime::UiLayoutScale uiScale)
    -> Result<AssetBrowserSplitLayout>;

} // namespace duct::editor
