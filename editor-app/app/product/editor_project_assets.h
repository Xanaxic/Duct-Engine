#pragma once

#include "engine/core/config/project_config.h"
#include "engine/jobs/job_system.h"
#include "engine/platform/native_dialog.h"
#include "engine/ui/editor_surfaces/editor_asset_drag_payload.h"
#include "tools/asset_database/project_asset_catalog.h"
#include "tools/asset_importer/project_asset_import.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace duct::core {
class TypeRegistry;
}
namespace duct::scene {
class SceneWorld;
}

namespace duct::io {
class VFS;
}
namespace duct::resource {
class AssetRegistry;
class ResourceRegistry;
} // namespace duct::resource

namespace duct::editor {

struct EditorMeshPlacementAssets {
    core::AssetId meshId;
    core::AssetId materialId;
    std::string name;
};

struct EditorProjectAssetSnapshot {
    core::ProjectId projectId{};
    std::uint64_t sessionEpoch = 0;
    std::uint64_t revision = 0;
    asset_database::ProjectAssetCatalog catalog{};
    std::vector<core::AssetId> reloadRequired;
};

struct EditorFolderTrashPreviewEntry {
    core::AssetId sourceId{};
    std::string sourcePath;
    std::string typeName;
};

struct EditorFolderTrashPreview {
    std::string folderName;
    std::vector<EditorFolderTrashPreviewEntry> entries;
};

// Owner-thread API. Workers retain only an owned request and a cancellable result mailbox.
class EditorProjectAssets final {
  public:
    EditorProjectAssets() = default;
    ~EditorProjectAssets();
    EditorProjectAssets(const EditorProjectAssets&) = delete;
    auto operator=(const EditorProjectAssets&) -> EditorProjectAssets& = delete;

    [[nodiscard]] auto Open(const config::Project& project, jobs::JobSystem& jobs,
                            resource::AssetRegistry* registry = nullptr, io::VFS* vfs = nullptr)
        -> Result<void>;
    [[nodiscard]] auto Refresh() -> Result<void>;
    /// Adopt the initial catalog before the first scene extraction can resolve assets.
    [[nodiscard]] auto CompleteInitialQuery() -> Result<void>;
    [[nodiscard]] auto ImportSource(const std::filesystem::path& source,
                                    const std::filesystem::path& contentFolder,
                                    std::optional<core::AssetId> expectedSourceId = {})
        -> Result<void>;
    [[nodiscard]] auto Reimport(std::string_view stableId) -> Result<void>;
    [[nodiscard]] auto Move(std::string_view stableId,
                            const std::filesystem::path& contentRelativeDestination)
        -> Result<void>;
    [[nodiscard]] auto CreateFolder(const std::filesystem::path& contentRelativePath)
        -> Result<void>;
    [[nodiscard]] auto RenameFolder(const std::filesystem::path& contentRelativeFolder,
                                    std::string_view newName) -> Result<void>;
    [[nodiscard]] auto RegisterAuthoredSource(const std::filesystem::path& source) -> Result<void>;
    [[nodiscard]] auto PrepareMeshPlacement(const EditorAssetDragPayload& payload,
                                            resource::ResourceRegistry& resources)
        -> Result<EditorMeshPlacementAssets>;
    [[nodiscard]] auto Trash(std::string_view stableId, const scene::SceneWorld& scene,
                             core::TypeRegistry& types) -> Result<void>;
    [[nodiscard]] auto PreviewTrashFolder(const std::filesystem::path& contentRelativeFolder,
                                          const scene::SceneWorld& scene, core::TypeRegistry& types,
                                          const std::filesystem::path& activeSceneSource = {})
        -> Result<EditorFolderTrashPreview>;
    [[nodiscard]] auto TrashFolder(const std::filesystem::path& contentRelativeFolder,
                                   const scene::SceneWorld& scene, core::TypeRegistry& types,
                                   const std::filesystem::path& activeSceneSource = {})
        -> Result<void>;
    [[nodiscard]] auto Restore(std::string_view stableId) -> Result<void>;
    [[nodiscard]] auto IsSceneMutationBlocked() const noexcept -> bool {
        return sceneMutationBlocked_;
    }
    [[nodiscard]] auto BeginImportDialog(platform::Window& owner,
                                         const std::filesystem::path& contentFolder)
        -> Result<void>;
    [[nodiscard]] auto Poll() -> Result<void>;
    void Close() noexcept;
    [[nodiscard]] auto Snapshot() const noexcept
        -> const std::shared_ptr<const EditorProjectAssetSnapshot>& {
        return snapshot_;
    }
    [[nodiscard]] auto Diagnostic() const noexcept -> std::string_view { return diagnostic_; }
    [[nodiscard]] auto IsOpen() const noexcept -> bool { return project_.has_value(); }
    [[nodiscard]] auto HasPendingNativeDialog() const noexcept -> bool {
        return dialog_.has_value();
    }
    [[nodiscard]] auto IsScanning() const noexcept -> bool {
        return operation_ != nullptr || dialog_.has_value();
    }
    [[nodiscard]] auto CanImport() const noexcept -> bool {
        return project_ && registry_ && vfs_ && !IsScanning();
    }

  private:
    struct Operation;
    [[nodiscard]] auto ResolveSource(std::string_view stableId, bool allowTrashed = false) const
        -> Result<asset_database::ProjectAssetRecord>;
    [[nodiscard]] auto
    SubmitWrite(std::function<Result<std::string>(const std::atomic_bool&)> write) -> Result<void>;
    [[nodiscard]] auto AdoptCatalog(EditorProjectAssetSnapshot& snapshot) -> Result<void>;
    bool sceneMutationBlocked_ = false;
    resource::AssetRegistry* registry_ = nullptr;
    io::VFS* vfs_ = nullptr;
    std::string virtualRoot_;
    std::vector<core::AssetId> registeredAssets_;
    std::optional<platform::NativeDialogOperation> dialog_;
    std::filesystem::path dialogFolder_;
    std::shared_ptr<Operation> operation_{};
    jobs::JobCounter counter_{};
    jobs::JobSystem* jobs_ = nullptr;
    std::optional<config::Project> project_{};
    std::shared_ptr<const EditorProjectAssetSnapshot> snapshot_{};
    std::uint64_t epoch_ = 0;
    std::uint64_t revision_ = 0;
    std::string diagnostic_{"Asset Browser requires an open project."};
};

} // namespace duct::editor
