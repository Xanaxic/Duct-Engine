#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/asset_id.h"
#include "engine/scene/scene_serializer.h"
#include "engine/ui/editor_surfaces/editor_asset_browser_surface.h"
#include "tools/asset_database/project_asset_catalog.h"

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace duct::scene {
class World;
}

namespace duct::editor {

inline constexpr std::string_view kProjectContentRootId = "content:/";
inline constexpr std::string_view kProjectTrashRootId = "trash:/";
inline constexpr std::string_view kAssetBrowserAssetKeyPrefix = "asset:";

[[nodiscard]] auto AssetIdFromBrowserKey(std::string_view key) -> Result<core::AssetId>;

struct ProjectContentFolder {
    std::string stableId{};
    std::string label{};
    std::string relativePath{};
    std::size_t parentIndex = asset_browser::kNoFolder;
    std::size_t depth = 0;
    bool expandable = false;
    bool expanded = false;
    bool contentFolder = true;
};

struct BakedReflectionAsset {
    std::string sourcePath;
    core::AssetId assetId{};
    core::AssetId sourceScene{};
    core::SceneEntityId probeId{};
    std::string name{"Missing Probe"};
    std::string hierarchyPath;
    std::string diagnostic;
};

// Same naming rules for the saved directory and the owner-thread live World overlay.
void ResolveBakedReflectionNames(core::AssetId sourceScene,
                                 std::span<const scene::EntityName> names,
                                 std::span<BakedReflectionAsset> reflections);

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
    std::string displayLocation{};
    std::optional<BakedReflectionAsset> bakedReflection{};
    std::size_t childCount = 0;
    bool expanded = false;
    bool sourceAvailable = false;
    bool trashed = false;
    std::optional<AssetDragPayload> dragPayload;
    ui_theme::EditorIconRole icon = ui_theme::EditorIconRole::EditorObject;
    asset_browser::PreviewKind preview = asset_browser::PreviewKind::Generic;
};

class AssetBrowserCatalog final {
  public:
    [[nodiscard]] static auto FromCatalog(const asset_database::Catalog& catalog,
                                          core::ProjectId projectId = {},
                                          std::uint64_t sessionEpoch = 0,
                                          std::span<const BakedReflectionAsset> reflections = {})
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
    asset_browser::ViewMode viewMode = asset_browser::ViewMode::Grid;
    asset_browser::Filter filter = asset_browser::Filter::All;
    asset_browser::Sort sort = asset_browser::Sort::Name;
    asset_browser::ThumbnailSize thumbnailSize = asset_browser::ThumbnailSize::Medium;
    std::unordered_set<std::string> collapsedFolderIds{};
    std::unordered_set<std::string> expandedAssetIds{};
    std::vector<std::string> history{std::string(kProjectContentRootId)};
    std::size_t historyIndex = 0;
    asset_browser::UiState surface{};
};

class AssetBrowserProjection final {
  public:
    [[nodiscard]] static auto
    Project(const AssetBrowserCatalog& catalog, const AssetBrowserProductState& state,
            core::AssetId activeScene = {}, const scene::World* liveWorld = nullptr)
        -> Result<AssetBrowserProjection>;

    AssetBrowserProjection(const AssetBrowserProjection&) = delete;
    auto operator=(const AssetBrowserProjection&) -> AssetBrowserProjection& = delete;
    AssetBrowserProjection(AssetBrowserProjection&& other) noexcept;
    auto operator=(AssetBrowserProjection&& other) noexcept -> AssetBrowserProjection&;

    [[nodiscard]] auto Model() const noexcept -> const asset_browser::Model&;
    [[nodiscard]] auto Capabilities() const noexcept -> asset_browser::Capabilities;
    [[nodiscard]] auto HasFolder(std::string_view stableId) const noexcept -> bool;
    [[nodiscard]] auto HasAsset(std::string_view stableId) const noexcept -> bool;
    [[nodiscard]] auto FolderExpandable(std::string_view stableId) const -> Result<bool>;

  private:
    AssetBrowserProjection() = default;
    void RebuildModel();

    std::vector<ProjectContentFolder> folderStorage_{};
    std::vector<ProjectContentAsset> assetStorage_{};
    std::vector<asset_browser::FolderModel> folders_{};
    std::vector<asset_browser::AssetModel> assets_{};
    std::string currentFolderId_{};
    std::string selectedAssetId_{};
    std::string selectedFolderId_{};
    std::string search_{};
    asset_browser::ViewMode viewMode_ = asset_browser::ViewMode::Grid;
    asset_browser::Filter filter_ = asset_browser::Filter::All;
    asset_browser::Sort sort_ = asset_browser::Sort::Name;
    asset_browser::ThumbnailSize thumbnailSize_ = asset_browser::ThumbnailSize::Medium;
    bool canNavigateBack_ = false;
    bool canNavigateForward_ = false;
    asset_browser::Model model_{};
};

[[nodiscard]] auto OverlayAssetBrowserSessionCapabilities(asset_browser::Capabilities catalog,
                                                          bool sessionIdle, bool canImport,
                                                          bool nameEditActive) noexcept
    -> asset_browser::Capabilities;

void ReconcileAssetBrowserState(const AssetBrowserCatalog& catalog,
                                AssetBrowserProductState& state);

[[nodiscard]] auto ValidateAssetBrowserProductState(const AssetBrowserCatalog& catalog,
                                                    const AssetBrowserProductState& state)
    -> Result<void>;

} // namespace duct::editor
