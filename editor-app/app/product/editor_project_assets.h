#pragma once

#include "editor-app/app/product/editor_resource_lease.h"
#include "editor-app/app/product/projection/editor_asset_browser_projector.h"
#include "engine/core/config/project_config.h"
#include "engine/core/error/error.h"
#include "engine/jobs/job_system.h"
#include "engine/platform/native_dialog.h"
#include "engine/ui/editor_framework/editor_document_id.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_surfaces/editor_asset_drag_payload.h"
#include "tools/asset_database/lighting_bake_package.h"
#include "tools/asset_database/project_asset_catalog.h"
#include "tools/asset_database/project_asset_write_session.h"
#include "tools/asset_importer/project_asset_import.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace duct::core {
class TypeRegistry;
}
namespace duct::scene {
class World;
}

namespace duct::io {
class VFS;
}
namespace duct::resource {
class AssetRegistry;
class Registry;
} // namespace duct::resource

namespace duct::editor_framework {
class DocumentRegistry;
}

namespace duct::editor {

struct MeshPlacementAssets {
    core::AssetId meshId;
    std::vector<core::AssetId> materialIds;
    std::string name;
    ResourceLease lease;
};

struct ProjectAssetSnapshot {
    core::ProjectId projectId{};
    std::uint64_t sessionEpoch = 0;
    std::uint64_t revision = 0;
    asset_database::Catalog catalog{};
    std::vector<BakedLightingAsset> bakedLighting;
    std::unordered_map<core::AssetId, asset_database::LightmapRecipeQuality, core::AssetIdHash>
        lightmapQuality;
    std::vector<core::AssetId> reboundAssets;
};

struct FolderTrashPreviewEntry {
    core::AssetId sourceId{};
    std::string sourcePath;
    std::string typeName;
};

struct FolderTrashPreview {
    std::string folderName;
    std::vector<FolderTrashPreviewEntry> entries;
};

struct FolderTrashPreviewResult {
    std::uint64_t requestId = 0;
    std::uint64_t sessionEpoch = 0;
    std::optional<FolderTrashPreview> preview;
    std::string error;
};

enum class AssetCommitState { NotCommitted, Committed, RecoveryRequired };
enum class AssetCatalogState { Pending, Published, Failed };
enum class AssetWriteAdmission { Healthy, RecoveryRequired, Recovering };

struct AssetOperationReceipt {
    std::uint64_t operationId = 0;
    std::uint64_t sessionEpoch = 0;
    AssetCommitState commitState = AssetCommitState::NotCommitted;
    AssetCatalogState catalogState = AssetCatalogState::Pending;
    bool terminal = false;
    std::uint64_t catalogRevision = 0;
    std::vector<resource::ManifestEntry> artifacts;
    std::vector<std::string> warnings{};
    std::string writeDiagnostic{};
    std::string catalogDiagnostic{};
    std::optional<Error> writeError{};
    std::optional<Error> catalogError{};
};

// Owner-thread API. Workers retain only an owned request and a cancellable result mailbox.
class ProjectAssets final {
  public:
    ProjectAssets() = default;
    ~ProjectAssets();
    ProjectAssets(const ProjectAssets&) = delete;
    auto operator=(const ProjectAssets&) -> ProjectAssets& = delete;

    [[nodiscard]] auto Open(const config::Project& project, jobs::JobSystem& jobs,
                            resource::AssetRegistry* registry = nullptr, io::VFS* vfs = nullptr,
                            editor_framework::DocumentRegistry* documents = nullptr)
        -> Result<void>;
    [[nodiscard]] auto Refresh() -> Result<void>;
    [[nodiscard]] auto ValidateWriteAdmission() const -> Result<void>;
    void NotifyAuthoredSourceCommitted(std::string cleanupDiagnostic);
    // Borrowed from the adopted snapshot; valid until the next catalog adoption or Close.
    [[nodiscard]] auto FindLightingBakeScene(core::AssetId scene) const
        -> const asset_database::CatalogRecord*;
    // Select by adopted ownership, authored associations and this Scene's on-disk directory.
    // Selected recipes/sidecars are revalidated; unrelated damaged recipes keep local diagnostics.
    [[nodiscard]] auto ReadLightingBakeTargets(core::AssetId sourceScene,
                                               std::span<const core::AssetId> associated = {}) const
        -> Result<std::vector<asset_database::LightingBakeTarget>>;
    [[nodiscard]] auto PrepareLightingBakeTargets(
        core::AssetId sourceScene, std::span<const core::SceneEntityId> probes,
        resource::AssetKindId kind = resource::asset_kind_ids::kReflectionProbe,
        std::span<const core::AssetId> associated = {})
        -> Result<std::vector<asset_database::LightingBakeTarget>>;
    [[nodiscard]] auto PublishLightingBake(
        std::vector<asset_database::LightingBakeTarget> targets,
        std::vector<resource::ReflectionProbeData> probes, std::uint32_t sampleCount,
        const std::function<void(asset_database::CommitStage, std::size_t)>& observe = {},
        std::vector<resource::IrradianceVolumeData> irradiance = {},
        std::optional<resource::LightmapResourceDesc> lightmap = std::nullopt,
        std::string lightmapSourceRevision = {})
        -> Result<std::shared_ptr<const AssetOperationReceipt>>;
    void CancelOperation(std::uint64_t operationId) noexcept;
    /// Adopt the initial catalog before the first scene extraction can resolve assets.
    [[nodiscard]] auto CompleteInitialQuery() -> Result<void>;
    [[nodiscard]] auto ImportSource(const std::filesystem::path& source,
                                    const std::filesystem::path& contentFolder,
                                    std::optional<core::AssetId> expectedSourceId = {})
        -> Result<void>;
    [[nodiscard]] auto Reimport(core::AssetId selectedId) -> Result<void>;
    [[nodiscard]] auto Move(core::AssetId selectedId,
                            const std::filesystem::path& contentRelativeDestination)
        -> Result<void>;
    [[nodiscard]] auto CreateFolder(const std::filesystem::path& contentRelativePath)
        -> Result<void>;
    [[nodiscard]] auto
    RenameFolder(const std::filesystem::path& contentRelativeFolder, std::string_view newName,
                 const std::function<void(asset_database::CommitStage, std::size_t)>& observe = {})
        -> Result<void>;
    [[nodiscard]] auto RegisterAuthoredSource(const std::filesystem::path& source) -> Result<void>;
    [[nodiscard]] auto PrepareMeshPlacement(const AssetDragPayload& payload,
                                            resource::Registry& resources)
        -> Result<MeshPlacementAssets>;
    [[nodiscard]] auto Trash(core::AssetId selectedId, const scene::World& scene,
                             core::TypeRegistry& types) -> Result<void>;
    [[nodiscard]] auto PreviewTrashFolder(const std::filesystem::path& contentRelativeFolder,
                                          const scene::World& scene, core::TypeRegistry& types,
                                          const std::filesystem::path& activeSceneSource = {})
        -> Result<std::uint64_t>;
    void CancelTrashPreview(std::uint64_t requestId) noexcept;
    [[nodiscard]] auto TrashPreview() const noexcept
        -> const std::optional<FolderTrashPreviewResult>& {
        return trashPreview_;
    }
    [[nodiscard]] auto TrashFolder(const std::filesystem::path& contentRelativeFolder,
                                   const scene::World& scene, core::TypeRegistry& types,
                                   const std::filesystem::path& activeSceneSource = {})
        -> Result<void>;
    [[nodiscard]] auto Restore(core::AssetId selectedId) -> Result<void>;
    [[nodiscard]] auto IsSceneMutationBlocked() const noexcept -> bool {
        return sceneMutationBlocked_;
    }
    [[nodiscard]] auto BeginImportDialog(platform::Window& owner,
                                         const std::filesystem::path& contentFolder)
        -> Result<void>;
    [[nodiscard]] auto Poll() -> Result<void>;
    void Close() noexcept;
    [[nodiscard]] auto Snapshot() const noexcept
        -> const std::shared_ptr<const ProjectAssetSnapshot>& {
        return snapshot_;
    }
    [[nodiscard]] auto Diagnostic() const noexcept -> std::string_view { return diagnostic_; }
    [[nodiscard]] auto OperationReceipt() const noexcept -> const AssetOperationReceipt& {
        return receipt_;
    }
    [[nodiscard]] auto WriteAdmission() const noexcept -> AssetWriteAdmission {
        return writeAdmission_;
    }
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
    struct WriteResult {
        std::string feedback;
        std::vector<resource::ManifestEntry> artifacts;
        std::vector<std::string> warnings{};
    };
    [[nodiscard]] auto ResolveSource(core::AssetId selectedId, bool allowTrashed = false) const
        -> Result<asset_database::CatalogRecord>;
    [[nodiscard]] auto
    SubmitWrite(std::function<Result<WriteResult>(const std::atomic_bool&)> write,
                bool blockScene = true, std::shared_ptr<AssetOperationReceipt> completion = {})
        -> Result<void>;
    [[nodiscard]] static auto QuerySnapshot(const asset_database::CatalogQuery& query,
                                            const std::atomic_bool& cancelled)
        -> Result<ProjectAssetSnapshot>;
    [[nodiscard]] auto AdoptCatalog(ProjectAssetSnapshot& snapshot,
                                    std::span<const resource::ManifestEntry> expected = {})
        -> Result<void>;
    [[nodiscard]] auto ValidateFolderTrashDocuments(const std::filesystem::path& folder) const
        -> Result<void>;
    [[nodiscard]] auto CollectFolderRenameDocuments(const std::filesystem::path& folder,
                                                    const std::filesystem::path& destinationFolder)
        -> Result<void>;
    [[nodiscard]] auto ApplyPendingFolderRelocation() -> Result<void>;
    struct FolderDocumentRelocation {
        editor_framework::DocumentInstanceId handle{};
        editor_framework::DocumentId previousId{};
        std::filesystem::path nextAbsolute{};
        std::filesystem::path nextProjectRelative{};
        std::string revision{};
    };
    std::vector<FolderDocumentRelocation> pendingDocumentRelocations_{};
    std::filesystem::path pendingDefaultScene_{};
    bool pendingFolderRelocation_ = false;
    editor_framework::DocumentRegistry* documents_ = nullptr;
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
    std::shared_ptr<const ProjectAssetSnapshot> snapshot_{};
    std::uint64_t epoch_ = 0;
    std::uint64_t revision_ = 0;
    std::string diagnostic_{"Asset Browser requires an open project."};
    std::uint64_t nextOperationId_ = 1;
    AssetOperationReceipt receipt_;
    AssetWriteAdmission writeAdmission_ = AssetWriteAdmission::Healthy;
    std::optional<FolderTrashPreviewResult> trashPreview_;
};

} // namespace duct::editor
