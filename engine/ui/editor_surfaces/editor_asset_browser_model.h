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

inline constexpr std::size_t kEditorAssetBrowserNoFolder = std::numeric_limits<std::size_t>::max();

enum class EditorAssetBrowserViewMode : std::uint8_t {
    Grid,
    List,
};

enum class EditorAssetBrowserFilter : std::uint8_t {
    All,
    StaticMesh,
    Scene,
    Material,
    Texture,
};

enum class EditorAssetBrowserSort : std::uint8_t {
    Name,
    Type,
};

enum class EditorAssetBrowserThumbnailSize : std::uint8_t {
    Small,
    Medium,
    Large,
};

enum class EditorAssetBrowserPreviewKind : std::uint8_t {
    Mesh,
    Prefab,
    Material,
    Texture,
    Scene,
    Generic,
};

struct EditorAssetBrowserFolderModel {
    std::string_view stableId{};
    std::string_view label{};
    std::size_t parentIndex = kEditorAssetBrowserNoFolder;
    std::size_t depth = 0;
    bool expandable = false;
    bool expanded = false;
    bool contentFolder = true;
};

struct EditorAssetBrowserAssetModel {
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
    std::optional<EditorAssetDragPayload> dragPayload{};
    ui_theme::EditorIconRole icon = ui_theme::EditorIconRole::EditorMesh;
    EditorAssetBrowserPreviewKind preview = EditorAssetBrowserPreviewKind::Mesh;
};

// The caller owns all business state and borrowed strings. Assets are the candidates supplied by
// the active folder owner; this model only projects editor presentation state over that span.
struct EditorAssetBrowserModel {
    std::span<const EditorAssetBrowserFolderModel> folders{};
    std::span<const EditorAssetBrowserAssetModel> assets{};
    std::string_view currentFolderId{};
    std::string_view selectedAssetId{};
    std::string_view selectedFolderId{};
    std::string_view editingFolderId{};
    std::string_view editingFolderName{};
    bool editingFolderFocus = false;
    std::string_view search{};
    EditorAssetBrowserViewMode viewMode = EditorAssetBrowserViewMode::Grid;
    EditorAssetBrowserFilter filter = EditorAssetBrowserFilter::All;
    EditorAssetBrowserSort sort = EditorAssetBrowserSort::Name;
    EditorAssetBrowserThumbnailSize thumbnailSize = EditorAssetBrowserThumbnailSize::Medium;
    bool canNavigateBack = false;
    bool canNavigateForward = false;
};

struct EditorAssetBrowserContentLayout {
    bool scrollbarVisible = false;
    float contentWidth = 0.0F;
    float itemWidth = 0.0F;
    float itemHeight = 0.0F;
    float contentHeight = 0.0F;
    float maxScroll = 0.0F;
    std::size_t columns = 1;
};

struct EditorAssetBrowserSourceLayout {
    bool scrollbarVisible = false;
    float rowWidth = 0.0F;
    float contentHeight = 0.0F;
    float maxScroll = 0.0F;
};

struct EditorAssetBrowserToolbarLayout {
    bool compact = false;
    dgui::DguiRect search{};
    dgui::DguiRect filter{};
    dgui::DguiRect sort{};
    dgui::DguiRect grid{};
    dgui::DguiRect list{};
    dgui::DguiRect size{};
};

struct EditorAssetBrowserSplitLayout {
    float maximumSourcesWidth = 0.0F;
    float effectiveSourcesWidth = 0.0F;
    float sourcesWidth = 0.0F;
    float contentWidth = 0.0F;
};

[[nodiscard]] auto ValidateEditorAssetBrowserModel(const EditorAssetBrowserModel& model)
    -> Result<void>;
[[nodiscard]] auto ProjectEditorAssetBrowserFolders(const EditorAssetBrowserModel& model)
    -> Result<std::vector<std::size_t>>;
[[nodiscard]] auto ProjectEditorAssetBrowserAssets(const EditorAssetBrowserModel& model)
    -> Result<std::vector<std::size_t>>;
[[nodiscard]] auto ProjectEditorAssetBrowserChildFolders(const EditorAssetBrowserModel& model)
    -> Result<std::vector<std::size_t>>;

[[nodiscard]] auto ComputeEditorAssetBrowserContentLayout(
    float availableWidth, float availableHeight, std::size_t itemCount,
    EditorAssetBrowserViewMode viewMode, EditorAssetBrowserThumbnailSize thumbnailSize,
    ui_runtime::UiLayoutScale uiScale) -> Result<EditorAssetBrowserContentLayout>;
[[nodiscard]] auto ComputeEditorAssetBrowserSourceLayout(float availableWidth,
                                                         float availableHeight,
                                                         std::size_t visibleFolderCount,
                                                         ui_runtime::UiLayoutScale uiScale)
    -> Result<EditorAssetBrowserSourceLayout>;
[[nodiscard]] auto ComputeEditorAssetBrowserToolbarLayout(const dgui::DguiRect& toolbar,
                                                          ui_runtime::UiLayoutScale uiScale)
    -> Result<EditorAssetBrowserToolbarLayout>;
[[nodiscard]] auto
ComputeEditorAssetBrowserSplitLayout(float bodyWidth, float preferredSourcesWidth, bool sourcesOpen,
                                     ui_runtime::UiLayoutScale uiScale)
    -> Result<EditorAssetBrowserSplitLayout>;

} // namespace duct::editor
