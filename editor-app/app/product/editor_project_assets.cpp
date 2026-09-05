#include "editor_project_assets.h"
#include "editor_asset_references.h"
#include "engine/scene/scene_serializer.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/resource/asset_registry.h"
#include "tools/asset_database/project_asset_write_session.h"
#include "tools/asset_importer/project_asset_files.h"

#include <algorithm>
#include <array>
#include <limits>
#include <map>
#include <mutex>

namespace duct::editor {

struct EditorProjectAssets::Operation {
    std::atomic_bool cancelled = false;
    std::uint64_t epoch = 0;
    std::mutex mutex{};
    std::optional<Result<asset_database::ProjectAssetCatalog>> result{};
    std::string feedback;
};

EditorProjectAssets::~EditorProjectAssets() {
    Close();
}

auto EditorProjectAssets::Open(const config::Project& project, jobs::JobSystem& jobs,
                               resource::AssetRegistry* registry, io::VFS* vfs) -> Result<void> {
    Close();
    if ((registry == nullptr) != (vfs == nullptr))
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Project asset runtime bindings must be paired",
                                 ErrorSubsystem::Editor);
    if (project.id.IsNull()) {
        diagnostic_ = "Asset queries require a valid ProjectId.";
        return Result<void>::Err(ErrorCode::InvalidData, diagnostic_, ErrorSubsystem::Editor);
    }
    static std::atomic_uint64_t nextEpoch = 1;
    auto epoch = nextEpoch.load();
    do {
        if (epoch == std::numeric_limits<std::uint64_t>::max()) {
            return Result<void>::Err(ErrorCode::InvalidState, "Asset session epoch exhausted",
                                     ErrorSubsystem::Editor);
        }
    } while (!nextEpoch.compare_exchange_weak(epoch, epoch + 1));
    epoch_ = epoch;
    project_ = project;
    revision_ = 0;
    jobs_ = &jobs;
    if (registry) {
        virtualRoot_ = "/project-assets/" + core::FormatGuid(project.id);
        auto mounted = vfs->Mount({virtualRoot_, project.projectRoot, 100});
        if (mounted.IsErr()) {
            virtualRoot_.clear();
            Close();
            return Result<void>::Err(std::move(mounted).TakeError());
        }
        registry_ = registry;
        vfs_ = vfs;
    }
    return Refresh();
}

auto EditorProjectAssets::BeginImportDialog(platform::Window& owner,
                                            const std::filesystem::path& contentFolder)
    -> Result<void> {
    if (!CanImport())
        return Result<void>::Err(ErrorCode::InvalidState, "Asset import requires an idle project",
                                 ErrorSubsystem::Editor);
    platform::NativeFileDialogDesc desc;
    desc.owner = &owner;
    desc.title = "Import Asset";
    desc.filters.push_back({"glTF model", "gltf;glb"});
    desc.initialDirectory = project_->contentRoot / contentFolder;
    DUCT_TRY_ASSIGN(auto operation, platform::BeginOpenFileDialog(desc));
    dialog_ = std::move(operation);
    dialogFolder_ = contentFolder;
    diagnostic_ = "Choose a glTF or GLB source...";
    return Result<void>::Ok();
}

auto EditorProjectAssets::ImportSource(const std::filesystem::path& source,
                                       const std::filesystem::path& contentFolder,
                                       std::optional<core::AssetId> expectedSourceId)
    -> Result<void> {
    if (!CanImport())
        return Result<void>::Err(ErrorCode::InvalidState, "Asset import requires an idle project",
                                 ErrorSubsystem::Editor);
    if (contentFolder.is_absolute() || contentFolder.has_root_name() ||
        std::ranges::any_of(contentFolder, [](const auto& part) { return part == ".."; }))
        return Result<void>::Err(ErrorCode::InvalidPath, "Asset destination escapes Content",
                                 ErrorSubsystem::Editor);
    asset_importer::ProjectAssetImportRequest request;
    request.projectRoot = project_->projectRoot;
    request.inputPath = source;
    request.outputPath = source.filename().replace_extension(".ductmesh");
    request.useArtifactCache = true;
    request.expectedSourceId = expectedSourceId;
    std::error_code ec;
    const auto sourcePath = std::filesystem::canonical(source, ec);
    if (ec)
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "Asset source is unavailable: " + ec.message(),
                                 ErrorSubsystem::Editor);
    const auto relative = sourcePath.lexically_relative(project_->contentRoot);
    if (relative.empty() || relative.is_absolute() ||
        std::ranges::any_of(relative, [](const auto& part) { return part == ".."; })) {
        request.destinationSourcePath =
            (project_->contentRoot / contentFolder / sourcePath.filename())
                .lexically_relative(project_->projectRoot);
    }
    return SubmitWrite([request](const std::atomic_bool& cancelled) -> Result<std::string> {
        DUCT_TRY_ASSIGN(auto imported, asset_importer::ImportProjectAsset(request, cancelled));
        std::string feedback = "Asset import published.";
        for (const auto& warning : imported.warnings)
            feedback += " " + warning;
        if (!imported.cleanupDiagnostic.empty())
            feedback += " " + imported.cleanupDiagnostic;
        return Result<std::string>::Ok(std::move(feedback));
    });
}

auto EditorProjectAssets::CreateFolder(const std::filesystem::path& contentRelativePath)
    -> Result<void> {
    if (!project_ || IsScanning())
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Folder creation requires an idle project",
                                 ErrorSubsystem::Editor);
    if (contentRelativePath.empty() || contentRelativePath.is_absolute() ||
        contentRelativePath.has_root_name() ||
        std::ranges::any_of(contentRelativePath,
                            [](const auto& part) { return part == ".." || part == "."; }))
        return Result<void>::Err(ErrorCode::InvalidPath, "Folder must belong to project Content",
                                 ErrorSubsystem::Editor);
    const auto root = project_->projectRoot;
    const auto relative = (project_->contentRoot / contentRelativePath).lexically_relative(root);
    return SubmitWrite([root, relative](const std::atomic_bool& cancelled) -> Result<std::string> {
        DUCT_TRY_ASSIGN(auto writer, asset_database::ProjectAssetWriteSession::Begin(root));
        const std::array folders{relative};
        DUCT_TRY_ASSIGN(auto committed, writer->Commit({}, cancelled, folders));
        return Result<std::string>::Ok(
            committed.cleanupDiagnostic.empty() ? "Folder created." : committed.cleanupDiagnostic);
    });
}

auto EditorProjectAssets::SubmitWrite(
    std::function<Result<std::string>(const std::atomic_bool&)> write) -> Result<void> {
    if (!project_ || IsScanning())
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Asset operation requires an idle project",
                                 ErrorSubsystem::Editor);
    auto operation = std::make_shared<Operation>();
    operation->epoch = epoch_;
    const asset_database::ProjectAssetQuery query{project_->projectRoot, project_->contentRoot};
    DUCT_TRY_ASSIGN(auto submitted,
                    jobs_->Submit(jobs::JobDesc{
                        .body =
                            [operation, write = std::move(write), query](jobs::JobContext&) {
                                auto result = [&]() -> Result<asset_database::ProjectAssetCatalog> {
                                    DUCT_TRY_ASSIGN(auto feedback, write(operation->cancelled));
                                    operation->feedback = std::move(feedback);
                                    return asset_database::QueryProjectAssets(query,
                                                                              operation->cancelled);
                                }();
                                std::scoped_lock lock(operation->mutex);
                                operation->result.emplace(std::move(result));
                            },
                        .debugName = "Editor.ProjectAssetWrite",
                    }));
    counter_ = submitted;
    operation_ = std::move(operation);
    diagnostic_ = "Processing asset operation...";
    return Result<void>::Ok();
}

auto EditorProjectAssets::ResolveSource(std::string_view stableId, bool allowTrashed) const
    -> Result<asset_database::ProjectAssetRecord> {
    if (!project_ || IsScanning() || !snapshot_)
        return Result<asset_database::ProjectAssetRecord>::Err(
            ErrorCode::InvalidState, "Asset operation requires an idle asset catalog",
            ErrorSubsystem::Editor);
    const auto& records = snapshot_->catalog.assets;
    const auto selected = std::ranges::find_if(records, [&](const auto& record) {
        return record.assetId && "asset:" + core::FormatGuid(*record.assetId) == stableId;
    });
    if (selected == records.end())
        return Result<asset_database::ProjectAssetRecord>::Err(
            ErrorCode::AssetNotFound, "Asset operation asset is no longer present",
            ErrorSubsystem::Editor);
    const auto source = std::ranges::find_if(records, [&](const auto& record) {
        return record.sourcePath == selected->sourcePath && record.subassetKey.empty();
    });
    if (source == records.end() || !source->assetId ||
        source->identity != asset_database::AssetIdentityState::Valid ||
        (source->presence != asset_database::AssetSourcePresence::Present &&
         !(allowTrashed && source->presence == asset_database::AssetSourcePresence::Trashed)))
        return Result<asset_database::ProjectAssetRecord>::Err(
            ErrorCode::InvalidState, "Asset operation requires a valid source identity",
            ErrorSubsystem::Editor);
    return Result<asset_database::ProjectAssetRecord>::Ok(*source);
}

auto EditorProjectAssets::Reimport(std::string_view stableId) -> Result<void> {
    DUCT_TRY_ASSIGN(auto source, ResolveSource(stableId));
    DUCT_TRY_ASSIGN(auto path, io::PathFromUtf8(source.sourcePath));
    return ImportSource(project_->projectRoot / path, {}, source.assetId);
}

auto EditorProjectAssets::Move(std::string_view stableId,
                               const std::filesystem::path& contentRelativeDestination)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto source, ResolveSource(stableId));
    if (contentRelativeDestination.is_absolute() || contentRelativeDestination.has_root_name())
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "Asset destination must be relative to Content",
                                 ErrorSubsystem::Editor);
    DUCT_TRY_ASSIGN(auto path, io::PathFromUtf8(source.sourcePath));
    asset_importer::ProjectAssetMoveRequest request{
        project_->projectRoot, project_->contentRoot, path,
        (project_->contentRoot / contentRelativeDestination)
            .lexically_relative(project_->projectRoot),
        *source.assetId};
    return SubmitWrite([request](const std::atomic_bool& cancelled) -> Result<std::string> {
        DUCT_TRY_ASSIGN(auto moved, asset_importer::MoveProjectAsset(request, cancelled));
        return Result<std::string>::Ok(moved.cleanupDiagnostic.empty() ? "Asset relocated."
                                                                       : moved.cleanupDiagnostic);
    });
}

auto EditorProjectAssets::Trash(std::string_view stableId, const scene::SceneWorld& sceneWorld,
                                core::TypeRegistry& types) -> Result<void> {
    DUCT_TRY_ASSIGN(auto source, ResolveSource(stableId));
    scene::SceneSerializer serializer(types);
    DUCT_TRY_ASSIGN(auto activeScene, serializer.Save(sceneWorld));
    DUCT_TRY_ASSIGN(auto path, io::PathFromUtf8(source.sourcePath));
    asset_importer::ProjectAssetMoveRequest request{
        project_->projectRoot, project_->contentRoot, path, {}, *source.assetId};
    sceneMutationBlocked_ = true;
    auto submitted = SubmitWrite([request, activeScene = std::move(activeScene)](
                                     const std::atomic_bool& cancelled) -> Result<std::string> {
        auto validate = [&](std::span<const core::AssetId> ids) {
            return ValidateProjectAssetRemoval(request.projectRoot, request.contentRoot,
                                               request.projectRoot / request.sourcePath, ids,
                                               activeScene, cancelled);
        };
        DUCT_TRY_ASSIGN(auto trashed,
                        asset_importer::TrashProjectAsset(request, validate, cancelled));
        return Result<std::string>::Ok(trashed.cleanupDiagnostic.empty()
                                           ? "Asset moved to Trash."
                                           : trashed.cleanupDiagnostic);
    });
    if (submitted.IsErr())
        sceneMutationBlocked_ = false;
    return submitted;
}

auto EditorProjectAssets::Restore(std::string_view stableId) -> Result<void> {
    DUCT_TRY_ASSIGN(auto source, ResolveSource(stableId, true));
    if (source.presence != asset_database::AssetSourcePresence::Trashed)
        return Result<void>::Err(ErrorCode::InvalidState, "Asset is not in Trash",
                                 ErrorSubsystem::Editor);
    const auto root = project_->projectRoot;
    const auto content = project_->contentRoot;
    const auto id = *source.assetId;
    return SubmitWrite([root, content,
                        id](const std::atomic_bool& cancelled) -> Result<std::string> {
        DUCT_TRY_ASSIGN(auto restored,
                        asset_importer::RestoreProjectAsset(root, content, id, cancelled));
        return Result<std::string>::Ok(
            restored.cleanupDiagnostic.empty() ? "Asset restored." : restored.cleanupDiagnostic);
    });
}

auto EditorProjectAssets::AdoptCatalog(EditorProjectAssetSnapshot& snapshot) -> Result<void> {
    if (!registry_)
        return Result<void>::Ok();
    std::map<std::string, std::vector<asset_database::ProjectAssetRecord*>> groups;
    for (auto& asset : snapshot.catalog.assets)
        groups[asset.sourcePath].push_back(&asset);
    for (auto& [source, records] : groups) {
        (void)source;
        resource::AssetManifest manifest;
        bool ready = true;
        for (auto* record : records) {
            if (record->identity != asset_database::AssetIdentityState::Valid ||
                record->presence == asset_database::AssetSourcePresence::Trashed ||
                record->artifactState != asset_database::AssetArtifactState::Recorded ||
                !record->artifact) {
                ready = false;
                break;
            }
            const auto& entry = *record->artifact;
            manifest.assets.push_back({entry.assetId, entry.artifactId, entry.typeName,
                                       entry.latestOutputPath, entry.kind, entry.slot});
            if (entry.kind == resource::ManifestAssetKind::Mesh)
                manifest.rootMeshAssetId = entry.assetId;
        }
        if (!ready)
            continue;
        auto mounted = resource::MountAssetManifest(manifest, *registry_, {virtualRoot_, true});
        if (mounted.IsErr()) {
            const bool bound = std::ranges::any_of(records, [&](const auto* record) {
                return registry_->IsRegistered(*record->assetId);
            });
            for (auto* record : records) {
                record->diagnostic =
                    (bound ? "ReloadRequired: " : "Runtime registration failed: ") +
                    std::string(mounted.GetError().Message());
                if (bound)
                    snapshot.reloadRequired.push_back(*record->assetId);
            }
            continue;
        }
        for (const auto& asset : mounted.Unwrap().assets)
            if (asset.newlyRegistered)
                registeredAssets_.push_back(asset.assetId);
    }
    return Result<void>::Ok();
}

auto EditorProjectAssets::Refresh() -> Result<void> {
    if (!project_ || jobs_ == nullptr || IsScanning() ||
        revision_ == std::numeric_limits<std::uint64_t>::max()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Asset refresh requires an idle open project session",
                                 ErrorSubsystem::Editor);
    }
    auto operation = std::make_shared<Operation>();
    operation->epoch = epoch_;
    const asset_database::ProjectAssetQuery query{project_->projectRoot, project_->contentRoot};
    auto submitted = jobs_->Submit(jobs::JobDesc{
        .body =
            [operation, query](jobs::JobContext&) {
                auto result = [&]() -> Result<asset_database::ProjectAssetCatalog> {
                    std::error_code ec;
                    const bool recoveryRequired = std::filesystem::exists(
                        query.projectRoot / ".duct/asset-transaction.json", ec);
                    if (ec) {
                        return Result<asset_database::ProjectAssetCatalog>::Err(
                            ErrorCode::InvalidPath,
                            "Cannot inspect asset recovery state: " + ec.message(),
                            ErrorSubsystem::Tooling);
                    }
                    if (operation->cancelled.load()) {
                        return Result<asset_database::ProjectAssetCatalog>::Err(
                            ErrorCode::OperationCancelled, "Asset query cancelled",
                            ErrorSubsystem::Tooling);
                    }
                    if (recoveryRequired) {
                        auto recovered =
                            asset_database::ProjectAssetWriteSession::Begin(query.projectRoot);
                        if (recovered.IsErr()) {
                            return Result<asset_database::ProjectAssetCatalog>::Err(
                                std::move(recovered).TakeError());
                        }
                    }
                    return asset_database::QueryProjectAssets(query, operation->cancelled);
                }();
                std::scoped_lock lock(operation->mutex);
                operation->result.emplace(std::move(result));
            },
        .debugName = "Editor.ProjectAssetQuery",
    });
    if (submitted.IsErr()) {
        diagnostic_ = std::string(submitted.GetError().Message());
        return Result<void>::Err(std::move(submitted).TakeError());
    }
    counter_ = submitted.Unwrap();
    operation_ = std::move(operation);
    diagnostic_ = "Reading project assets...";
    return Result<void>::Ok();
}

auto EditorProjectAssets::CompleteInitialQuery() -> Result<void> {
    if (!project_ || !operation_ || snapshot_ || revision_ != 0) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Initial asset query requires an unpublished project session",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY(jobs_->Wait(counter_));
    return Poll();
}

auto EditorProjectAssets::Poll() -> Result<void> {
    if (dialog_) {
        auto polled = dialog_->Poll();
        if (polled.IsErr()) {
            dialog_.reset();
            diagnostic_ = std::string(polled.GetError().Message());
            return Result<void>::Err(std::move(polled).TakeError());
        }
        if (polled.Unwrap().status == platform::NativeDialogOperationStatus::Pending)
            return Result<void>::Ok();
        dialog_.reset();
        if (!polled.Unwrap().path) {
            diagnostic_ = "Asset import cancelled.";
            return Result<void>::Ok();
        }
        auto imported = ImportSource(*polled.Unwrap().path, dialogFolder_);
        if (imported.IsErr())
            diagnostic_ = std::string(imported.GetError().Message());
        return imported;
    }
    if (!operation_ || !jobs_->IsComplete(counter_)) {
        return Result<void>::Ok();
    }
    auto operation = std::move(operation_);
    sceneMutationBlocked_ = false;
    auto waited = jobs_->Wait(counter_);
    counter_ = {};
    if (!project_ || operation->epoch != epoch_ || operation->cancelled.load()) {
        return Result<void>::Ok();
    }
    if (waited.IsErr()) {
        diagnostic_ = std::string(waited.GetError().Message());
        return Result<void>::Err(std::move(waited).TakeError());
    }
    std::scoped_lock lock(operation->mutex);
    if (!operation->result) {
        diagnostic_ = "Asset query completed without a result.";
        return Result<void>::Err(ErrorCode::InvalidState, diagnostic_, ErrorSubsystem::Editor);
    }
    if (operation->result->IsErr()) {
        diagnostic_ = std::string(operation->result->GetError().Message());
        return Result<void>::Err(std::move(*operation->result).TakeError());
    }
    auto next = std::make_shared<EditorProjectAssetSnapshot>();
    next->projectId = project_->id;
    next->sessionEpoch = epoch_;
    next->revision = ++revision_;
    next->catalog = std::move(*operation->result).Unwrap();
    DUCT_TRY(AdoptCatalog(*next));
    diagnostic_ = next->catalog.indexDiagnostic;
    if (diagnostic_.empty())
        diagnostic_ = operation->feedback;
    if (!next->catalog.indexDiagnostic.empty()) {
        DUCT_LOG_ERROR(log::Category{"AssetBrowser"}, "%s", next->catalog.indexDiagnostic.c_str());
    }
    snapshot_ = std::move(next);
    return Result<void>::Ok();
}

void EditorProjectAssets::Close() noexcept {
    sceneMutationBlocked_ = false;
    dialog_.reset();
    dialogFolder_.clear();
    if (operation_) {
        operation_->cancelled.store(true, std::memory_order_release);
        if (jobs_ != nullptr) {
            auto drained = jobs_->Wait(counter_);
            if (drained.IsErr()) {
                DUCT_LOG_ERROR_OBJECT(log::Category{"AssetBrowser"}, drained.GetError());
            }
        }
        operation_.reset();
    }
    counter_ = {};
    if (registry_) {
        for (const auto id : registeredAssets_) {
            auto removed = registry_->Unregister(id);
            if (removed.IsErr())
                DUCT_LOG_ERROR_OBJECT(log::Category{"AssetBrowser"}, removed.GetError());
        }
    }
    registeredAssets_.clear();
    if (vfs_ && !virtualRoot_.empty()) {
        auto unmounted = vfs_->Unmount(virtualRoot_);
        if (unmounted.IsErr())
            DUCT_LOG_ERROR_OBJECT(log::Category{"AssetBrowser"}, unmounted.GetError());
    }
    virtualRoot_.clear();
    registry_ = nullptr;
    vfs_ = nullptr;
    jobs_ = nullptr;
    project_.reset();
    snapshot_.reset();
    diagnostic_.clear();
}

} // namespace duct::editor
