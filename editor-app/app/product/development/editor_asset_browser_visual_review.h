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
class EditorAssetBrowserVisualReview final {
  public:
    [[nodiscard]] static auto Create() -> Result<EditorAssetBrowserVisualReview>;

    EditorAssetBrowserVisualReview() = default;
    EditorAssetBrowserVisualReview(const EditorAssetBrowserVisualReview& other);
    auto operator=(const EditorAssetBrowserVisualReview& other) -> EditorAssetBrowserVisualReview&;
    EditorAssetBrowserVisualReview(EditorAssetBrowserVisualReview&& other) noexcept;
    auto operator=(EditorAssetBrowserVisualReview&& other) noexcept
        -> EditorAssetBrowserVisualReview&;

    [[nodiscard]] auto Model() const noexcept -> const EditorAssetBrowserModel&;
    [[nodiscard]] auto UiState() const noexcept -> const EditorAssetBrowserUiState&;
    [[nodiscard]] auto Capabilities() const noexcept -> EditorAssetBrowserCapabilities;
    [[nodiscard]] auto Apply(std::span<const EditorAssetBrowserIntent> intents) -> Result<void>;

  private:
    struct FolderRecord {
        std::string stableId{};
        std::string label{};
        std::size_t parentIndex = kEditorAssetBrowserNoFolder;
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
        EditorAssetBrowserPreviewKind preview = EditorAssetBrowserPreviewKind::Mesh;
    };

    [[nodiscard]] auto ApplyOne(const EditorAssetBrowserIntent& intent) -> Result<void>;
    [[nodiscard]] auto HasFolder(std::string_view stableId) const noexcept -> bool;
    [[nodiscard]] auto FolderExpandable(std::string_view stableId) const noexcept -> bool;
    [[nodiscard]] auto HasCurrentFolderAsset(std::string_view stableId) const noexcept -> bool;
    void RebuildModel();

    EditorAssetBrowserProductState state_{};
    std::vector<FolderRecord> folderStorage_{};
    std::vector<AssetRecord> assetStorage_{};
    std::vector<EditorAssetBrowserFolderModel> folders_{};
    std::vector<EditorAssetBrowserAssetModel> assets_{};
    EditorAssetBrowserModel model_{};
};

} // namespace duct::editor
