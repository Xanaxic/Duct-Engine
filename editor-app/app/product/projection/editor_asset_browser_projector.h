#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_asset_browser_surface.h"
#include "tools/asset_database/project_asset_catalog.h"

#include <cstddef>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <unordered_set>
#include <vector>

namespace duct::editor {

inline constexpr std::string_view kEditorProjectContentRootId = "content:/";
inline constexpr std::string_view kEditorProjectTrashRootId = "trash:/";

struct EditorProjectContentFolder {
    std::string stableId{};
    std::string label{};
    std::string relativePath{};
    std::size_t parentIndex = kEditorAssetBrowserNoFolder;
    std::size_t depth = 0;
    bool expandable = false;
    bool expanded = false;
    bool contentFolder = true;
};

struct EditorProjectContentAsset {
    std::string stableId{};
    std::string parentFolderId{};
    std::string parentStableId{};
    std::string folderRelativePath{};
    std::string label{};
    std::string type{};
    std::string extension{};
    std::string size{};
    std::string modified{};
    std::string status{};
    std::string sourcePath{};
    std::string diagnostic{};
    std::size_t childCount = 0;
    bool expanded = false;
    bool sourceAvailable = false;
    bool trashed = false;
    std::optional<EditorAssetDragPayload> dragPayload;
    ui_theme::EditorIconRole icon = ui_theme::EditorIconRole::EditorObject;
    EditorAssetBrowserPreviewKind preview = EditorAssetBrowserPreviewKind::Generic;
};

class EditorAssetBrowserCatalog final {
  public:
    [[nodiscard]] static auto FromCatalog(const asset_database::ProjectAssetCatalog& catalog,
                                          std::span<const core::AssetId> reloadRequired = {},
                                          core::ProjectId projectId = {},
                                          std::uint64_t sessionEpoch = 0)
        -> Result<EditorAssetBrowserCatalog>;

    [[nodiscard]] auto Folders() const noexcept -> const std::vector<EditorProjectContentFolder>&;
    [[nodiscard]] auto Assets() const noexcept -> const std::vector<EditorProjectContentAsset>&;

  private:
    std::vector<EditorProjectContentFolder> folders_{};
    std::vector<EditorProjectContentAsset> assets_{};
};

struct EditorAssetBrowserProductState {
    std::string currentFolderId{std::string(kEditorProjectContentRootId)};
    std::string selectedAssetId{};
    std::string selectedFolderId{};
    std::string search{};
    EditorAssetBrowserViewMode viewMode = EditorAssetBrowserViewMode::Grid;
    EditorAssetBrowserFilter filter = EditorAssetBrowserFilter::All;
    EditorAssetBrowserSort sort = EditorAssetBrowserSort::Name;
    EditorAssetBrowserThumbnailSize thumbnailSize = EditorAssetBrowserThumbnailSize::Medium;
    std::unordered_set<std::string> collapsedFolderIds{};
    std::unordered_set<std::string> expandedAssetIds{};
    std::vector<std::string> history{std::string(kEditorProjectContentRootId)};
    std::size_t historyIndex = 0;
    EditorAssetBrowserUiState surface{};
};

class EditorAssetBrowserProjection final {
  public:
    [[nodiscard]] static auto Project(const EditorAssetBrowserCatalog& catalog,
                                      const EditorAssetBrowserProductState& state)
        -> Result<EditorAssetBrowserProjection>;

    EditorAssetBrowserProjection(const EditorAssetBrowserProjection&) = delete;
    auto operator=(const EditorAssetBrowserProjection&) -> EditorAssetBrowserProjection& = delete;
    EditorAssetBrowserProjection(EditorAssetBrowserProjection&& other) noexcept;
    auto operator=(EditorAssetBrowserProjection&& other) noexcept -> EditorAssetBrowserProjection&;

    [[nodiscard]] auto Model() const noexcept -> const EditorAssetBrowserModel&;
    [[nodiscard]] auto Capabilities() const noexcept -> EditorAssetBrowserCapabilities;
    [[nodiscard]] auto HasFolder(std::string_view stableId) const noexcept -> bool;
    [[nodiscard]] auto HasCurrentFolderAsset(std::string_view stableId) const noexcept -> bool;
    [[nodiscard]] auto FolderExpandable(std::string_view stableId) const -> Result<bool>;

  private:
    EditorAssetBrowserProjection() = default;
    void RebuildModel();

    std::vector<EditorProjectContentFolder> folderStorage_{};
    std::vector<EditorProjectContentAsset> assetStorage_{};
    std::vector<EditorAssetBrowserFolderModel> folders_{};
    std::vector<EditorAssetBrowserAssetModel> assets_{};
    std::string currentFolderId_{};
    std::string selectedAssetId_{};
    std::string selectedFolderId_{};
    std::string search_{};
    EditorAssetBrowserViewMode viewMode_ = EditorAssetBrowserViewMode::Grid;
    EditorAssetBrowserFilter filter_ = EditorAssetBrowserFilter::All;
    EditorAssetBrowserSort sort_ = EditorAssetBrowserSort::Name;
    EditorAssetBrowserThumbnailSize thumbnailSize_ = EditorAssetBrowserThumbnailSize::Medium;
    bool canNavigateBack_ = false;
    bool canNavigateForward_ = false;
    EditorAssetBrowserModel model_{};
};

[[nodiscard]] auto OverlayEditorAssetBrowserSessionCapabilities(
    EditorAssetBrowserCapabilities catalog, bool sessionIdle, bool canImport,
    bool folderEditActive) noexcept -> EditorAssetBrowserCapabilities;

void ReconcileEditorAssetBrowserState(const EditorAssetBrowserCatalog& catalog,
                                      EditorAssetBrowserProductState& state);

[[nodiscard]] auto
ValidateEditorAssetBrowserProductState(const EditorAssetBrowserCatalog& catalog,
                                       const EditorAssetBrowserProductState& state) -> Result<void>;

} // namespace duct::editor
