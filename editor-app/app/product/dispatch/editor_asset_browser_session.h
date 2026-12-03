#pragma once

#include "editor-app/app/product/editor_asset_browser_path_form.h"

#include <span>
#include <vector>

namespace duct::platform {
class Window;
}

namespace duct::editor {

enum class AssetBrowserNameEditKind : std::uint8_t {
    CreatedFolder,
    Folder,
    Asset,
};

struct AssetBrowserNameEdit {
    std::string itemId{};
    std::string parentFolderId{};
    std::string previousName{};
    std::string draft{};
    AssetBrowserNameEditKind kind = AssetBrowserNameEditKind::Folder;
    asset_browser::RenamePresentation presentation = asset_browser::RenamePresentation::Content;
    bool awaitingCatalog = false;
    bool focusRequested = false;
    std::uint64_t sessionEpoch = 0;
    std::uint64_t operationId = 0;
};

struct AssetPathForm {
    asset_browser::Action action = asset_browser::Action::Move;
    core::AssetId assetId{};
    std::string value{};
    std::string displayName{};
    std::string parentFolderId{};
    AssetPathDialogStatus dialog{};
    std::uint64_t revision = 0;
    bool folderTrash = false;
};

// Borrowed only for command application. Navigation needs no services; filesystem actions
// require assets, and Trash additionally requires the active scene and reflection types.
struct AssetBrowserServices {
    ProjectAssets* assets = nullptr;
    const AssetBrowserCatalog* catalog = nullptr;
    platform::Window* dialogOwner = nullptr;
    scene::World* scene = nullptr;
    core::TypeRegistry* types = nullptr;
    std::filesystem::path activeSceneSource{};
};

// Owns edits and filesystem-operation waits across frames. The product's accepted browsing
// state remains a value: Apply changes a candidate, and the product accepts it with the frame.
// Discarding that candidate never rolls back an operation already submitted to ProjectAssets.
class AssetBrowserSession {
  public:
    [[nodiscard]] auto Apply(AssetBrowserProductState& state,
                             const AssetBrowserProjection& projection,
                             std::span<const asset_browser::Intent> intents,
                             asset_browser::Capabilities capabilities,
                             const AssetBrowserServices& services = {}) -> Result<void>;
    [[nodiscard]] auto Locate(AssetBrowserProductState& state, const AssetBrowserCatalog& catalog,
                              core::AssetId asset) -> Result<void>;
    [[nodiscard]] auto Poll(AssetBrowserProductState& state, ProjectAssets& assets) -> Result<void>;
    void CommitPathForm(bool submitted, bool cancelled, const AssetBrowserServices& services);
    void QueuePaneAction(std::string_view action, const AssetBrowserProjection& projection,
                         asset_browser::Capabilities capabilities,
                         std::vector<asset_browser::Intent>& intents) const;
    [[nodiscard]] auto CanImport(const AssetBrowserProjection& projection,
                                 asset_browser::Capabilities capabilities) const -> bool;

    [[nodiscard]] auto NameEdit() const noexcept -> const std::optional<AssetBrowserNameEdit>& {
        return nameEdit_;
    }
    [[nodiscard]] auto PathForm() noexcept -> std::optional<AssetPathForm>& { return pathForm_; }
    [[nodiscard]] auto HasModal() const noexcept -> bool { return pathForm_.has_value(); }
    [[nodiscard]] auto Feedback() noexcept -> std::string& { return feedback_; }

  private:
    [[nodiscard]] auto CommitRename(ProjectAssets& assets) -> Result<void>;
    [[nodiscard]] auto CreateFolder(AssetBrowserProductState& state, std::string_view parent,
                                    const AssetBrowserServices& services) -> Result<void>;
    void StartRename(AssetBrowserProductState& state,
                     const asset_browser::BeginRenameIntent& intent,
                     const AssetBrowserServices& services);
    [[nodiscard]] auto OpenPathForm(asset_browser::Action action,
                                    const AssetBrowserProductState& state,
                                    const AssetBrowserProjection& projection,
                                    const AssetBrowserServices& services) -> Result<void>;
    void PrepareFolderTrash(std::string_view folderId, const AssetBrowserServices& services);

    std::optional<AssetBrowserNameEdit> nameEdit_{};
    std::optional<AssetPathForm> pathForm_{};
    std::string feedback_{};
    std::uint64_t feedbackOperationId_ = 0;
    std::uint64_t feedbackSessionEpoch_ = 0;
};

} // namespace duct::editor
