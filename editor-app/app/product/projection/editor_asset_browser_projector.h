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

inline constexpr std::string_view kProjectContentRootId = "content:/";
inline constexpr std::string_view kProjectTrashRootId = "trash:/";

struct ProjectContentFolder {
    std::string stableId{};
    std::string label{};
    std::string relativePath{};
    std::size_t parentIndex = kAssetBrowserNoFolder;
    std::size_t depth = 0;
    bool expandable = false;
    bool expanded = false;
    bool contentFolder = true;
};

struct ProjectContentAsset {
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
    std::optional<AssetDragPayload> dragPayload;
    ui_theme::EditorIconRole icon = ui_theme::EditorIconRole::EditorObject;
    AssetBrowserPreviewKind preview = AssetBrowserPreviewKind::Generic;
};

class AssetBrowserCatalog final {
  public:
    [[nodiscard]] static auto FromCatalog(const asset_database::ProjectAssetCatalog& catalog,
                                          std::span<const core::AssetId> reloadRequired = {},
                                          core::ProjectId projectId = {},
                                          std::uint64_t sessionEpoch = 0)
        -> Result<AssetBrowserCatalog>;

    [[nodiscard]] auto Folders() const noexcept -> const std::vector<ProjectContentFolder>&;
    [[nodiscard]] auto Assets() const noexcept -> const std::vector<ProjectContentAsset>&;

  private:
    std::vector<ProjectContentFolder> folders_{};
    std::vector<ProjectContentAsset> assets_{};
};

struct AssetBrowserProductState {
    std::string currentFolderId{std::string(kProjectContentRootId)};
    std::string selectedAssetId{};
    std::string selectedFolderId{};
    std::string search{};
    AssetBrowserViewMode viewMode = AssetBrowserViewMode::Grid;
    AssetBrowserFilter filter = AssetBrowserFilter::All;
    AssetBrowserSort sort = AssetBrowserSort::Name;
    AssetBrowserThumbnailSize thumbnailSize = AssetBrowserThumbnailSize::Medium;
    std::unordered_set<std::string> collapsedFolderIds{};
    std::unordered_set<std::string> expandedAssetIds{};
    std::vector<std::string> history{std::string(kProjectContentRootId)};
    std::size_t historyIndex = 0;
    AssetBrowserUiState surface{};
};

class AssetBrowserProjection final {
  public:
    [[nodiscard]] static auto Project(const AssetBrowserCatalog& catalog,
                                      const AssetBrowserProductState& state)
        -> Result<AssetBrowserProjection>;

    AssetBrowserProjection(const AssetBrowserProjection&) = delete;
    auto operator=(const AssetBrowserProjection&) -> AssetBrowserProjection& = delete;
    AssetBrowserProjection(AssetBrowserProjection&& other) noexcept;
    auto operator=(AssetBrowserProjection&& other) noexcept -> AssetBrowserProjection&;

    [[nodiscard]] auto Model() const noexcept -> const AssetBrowserModel&;
    [[nodiscard]] auto Capabilities() const noexcept -> AssetBrowserCapabilities;
    [[nodiscard]] auto HasFolder(std::string_view stableId) const noexcept -> bool;
    [[nodiscard]] auto HasCurrentFolderAsset(std::string_view stableId) const noexcept -> bool;
    [[nodiscard]] auto FolderExpandable(std::string_view stableId) const -> Result<bool>;

  private:
    AssetBrowserProjection() = default;
    void RebuildModel();

    std::vector<ProjectContentFolder> folderStorage_{};
    std::vector<ProjectContentAsset> assetStorage_{};
    std::vector<AssetBrowserFolderModel> folders_{};
    std::vector<AssetBrowserAssetModel> assets_{};
    std::string currentFolderId_{};
    std::string selectedAssetId_{};
    std::string selectedFolderId_{};
    std::string search_{};
    AssetBrowserViewMode viewMode_ = AssetBrowserViewMode::Grid;
    AssetBrowserFilter filter_ = AssetBrowserFilter::All;
    AssetBrowserSort sort_ = AssetBrowserSort::Name;
    AssetBrowserThumbnailSize thumbnailSize_ = AssetBrowserThumbnailSize::Medium;
    bool canNavigateBack_ = false;
    bool canNavigateForward_ = false;
    AssetBrowserModel model_{};
};

[[nodiscard]] auto OverlayAssetBrowserSessionCapabilities(
    AssetBrowserCapabilities catalog, bool sessionIdle, bool canImport,
    bool folderEditActive) noexcept -> AssetBrowserCapabilities;

void ReconcileAssetBrowserState(const AssetBrowserCatalog& catalog,
                                      AssetBrowserProductState& state);

[[nodiscard]] auto
ValidateAssetBrowserProductState(const AssetBrowserCatalog& catalog,
                                       const AssetBrowserProductState& state) -> Result<void>;

} // namespace duct::editor
