#pragma once

#include "editor-app/app/product/projection/editor_asset_browser_projector.h"
#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_asset_browser_surface.h"

#include <cstddef>
#include <span>
#include <string>
#include <unordered_set>
#include <vector>

namespace duct::editor {

// App-private deterministic Asset Browser state used only by the explicit visual-review launch
// mode. It owns its presentation model and never enters the normal project-content dispatcher.
class AssetBrowserVisualReview final {
  public:
    [[nodiscard]] static auto Create() -> Result<AssetBrowserVisualReview>;

    AssetBrowserVisualReview() = default;
    AssetBrowserVisualReview(const AssetBrowserVisualReview& other);
    auto operator=(const AssetBrowserVisualReview& other) -> AssetBrowserVisualReview&;
    AssetBrowserVisualReview(AssetBrowserVisualReview&& other) noexcept;
    auto operator=(AssetBrowserVisualReview&& other) noexcept
        -> AssetBrowserVisualReview&;

    [[nodiscard]] auto Model() const noexcept -> const asset_browser::Model&;
    [[nodiscard]] auto UiState() const noexcept -> const asset_browser::UiState&;
    [[nodiscard]] auto Capabilities() const noexcept -> asset_browser::Capabilities;
    [[nodiscard]] auto Apply(std::span<const asset_browser::Intent> intents) -> Result<void>;

  private:
    struct FolderRecord {
        std::string stableId{};
        std::string label{};
        std::size_t parentIndex = asset_browser::kNoFolder;
        std::size_t depth = 0;
        bool expandable = false;
    };

    struct AssetRecord {
        std::string stableId{};
        std::string parentFolderId{};
        std::string parentStableId{};
        std::string folderRelativePath{};
        std::string label{};
        std::string type{};
        std::string extension{};
        std::string size{};
        std::string modified{};
        std::size_t childCount = 0;
        bool expanded = false;
        ui_theme::EditorIconRole icon = ui_theme::EditorIconRole::EditorMesh;
        asset_browser::PreviewKind preview = asset_browser::PreviewKind::Mesh;
    };

    [[nodiscard]] auto ApplyOne(const asset_browser::Intent& intent) -> Result<void>;
    [[nodiscard]] auto HasFolder(std::string_view stableId) const noexcept -> bool;
    [[nodiscard]] auto FolderExpandable(std::string_view stableId) const noexcept -> bool;
    [[nodiscard]] auto HasCurrentFolderAsset(std::string_view stableId) const noexcept -> bool;
    void RebuildModel();

    AssetBrowserProductState state_{};
    std::vector<FolderRecord> folderStorage_{};
    std::vector<AssetRecord> assetStorage_{};
    std::vector<asset_browser::FolderModel> folders_{};
    std::vector<asset_browser::AssetModel> assets_{};
    asset_browser::Model model_{};
};

} // namespace duct::editor
