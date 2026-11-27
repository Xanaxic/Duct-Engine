#include "editor-app/app/product/editor_project_assets.h"
#include "editor-app/app/product/editor_asset_references.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "engine/scene/scene_serializer.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/resource/asset_registry.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "tools/asset_database/project_asset_write_session.h"
#include "tools/asset_importer/project_asset_files.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <exception>
#include <limits>
#include <map>
#include <mutex>
#include <span>
#include <string>

namespace duct::editor {
namespace {
auto FolderTrashTypeName(const std::filesystem::path& sourcePath) -> std::string {
    auto extension = sourcePath.extension().string();
    std::ranges::transform(extension, extension.begin(), [](unsigned char value) {
        return static_cast<char>(std::tolower(value));
    });
    if (extension == ".ductscene")
        return "Scene";
    return "Static Mesh";
}
auto ResolveActiveSceneSource(const config::Project& project, const std::filesystem::path& source)
    -> std::filesystem::path {
    if (source.empty())
        return {};
    return source.is_absolute() ? source : project.contentRoot / source;
}
auto FolderBelongsToContent(const std::filesystem::path& contentRelativeFolder) -> bool {
    return !contentRelativeFolder.is_absolute() && !contentRelativeFolder.has_root_name() &&
           std::ranges::none_of(contentRelativeFolder,
                                [](const auto& part) { return part == ".." || part == "."; });
}
auto FolderContainsPath(const std::filesystem::path& folder, const std::filesystem::path& path)
    -> bool {
    const auto relative = path.lexically_normal().lexically_relative(folder.lexically_normal());
    return !relative.empty() && !relative.is_absolute() && *relative.begin() != "..";
}
void AssignReceiptWriteError(AssetOperationReceipt& receipt, const Error& error) {
    receipt.writeError = error;
    receipt.writeDiagnostic = std::string(error.Message());
}
void AssignReceiptCatalogError(AssetOperationReceipt& receipt, const Error& error) {
    receipt.catalogError = error;
    receipt.catalogDiagnostic = std::string(error.Message());
}
} // namespace

struct ProjectAssets::Operation {
    std::atomic_bool cancelled = false;
    std::uint64_t epoch = 0;
    std::mutex mutex{};
    std::optional<Result<ProjectAssetSnapshot>> result{};
    std::string feedback;
    AssetOperationReceipt receipt;
    std::shared_ptr<AssetOperationReceipt> completion;
    std::uint64_t previewRequestId = 0;
    std::optional<Result<FolderTrashPreview>> previewResult;
};

ProjectAssets::~ProjectAssets() {
    Close();
}

auto ProjectAssets::Open(const config::Project& project, jobs::JobSystem& jobs,
                         resource::AssetRegistry* registry, io::VFS* vfs,
                         editor_framework::DocumentRegistry* documents) -> Result<void> {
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
    documents_ = documents;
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

auto ProjectAssets::BeginImportDialog(platform::Window& owner,
                                      const std::filesystem::path& contentFolder) -> Result<void> {
    if (!CanImport())
        return Result<void>::Err(ErrorCode::InvalidState, "Asset import requires an idle project",
                                 ErrorSubsystem::Editor);
    platform::NativeFileDialogDesc desc;
    desc.owner = &owner;
    desc.title = "Import Asset";
    desc.filters.push_back({"Importable assets", "gltf;glb;hdr"});
    desc.filters.push_back({"HDRI Environment", "hdr"});
    desc.initialDirectory = project_->contentRoot / contentFolder;
    DUCT_TRY_ASSIGN(auto operation, platform::BeginOpenFileDialog(desc));
    dialog_ = std::move(operation);
    dialogFolder_ = contentFolder;
    diagnostic_ = "Choose a glTF model or HDRI source...";
    return Result<void>::Ok();
}

auto ProjectAssets::ImportSource(const std::filesystem::path& source,
                                 const std::filesystem::path& contentFolder,
                                 std::optional<core::AssetId> expectedSourceId) -> Result<void> {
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
    auto extension = source.extension().string();
    std::ranges::transform(extension, extension.begin(), [](unsigned char value) {
        return static_cast<char>(std::tolower(value));
    });
    const bool hdri = extension == ".hdr";
    if (!hdri && extension != ".glb" && extension != ".gltf")
        return Result<void>::Err(ErrorCode::InvalidData, "Choose a glTF model or .hdr source",
                                 ErrorSubsystem::Editor);
    request.outputPath = source.filename().replace_extension(hdri ? ".ductenv" : ".ductmesh");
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
    return SubmitWrite([request, hdri,
                        jobs = jobs_](const std::atomic_bool& cancelled) -> Result<WriteResult> {
        if (hdri) {
            DUCT_TRY_ASSIGN(auto cleanup,
                            asset_importer::ImportProjectEnvironment(request, cancelled, *jobs));
            WriteResult result{.feedback = "HDRI environment imported."};
            if (!cleanup.empty())
                result.warnings.push_back(std::move(cleanup));
            return Result<WriteResult>::Ok(std::move(result));
        }
        DUCT_TRY_ASSIGN(auto imported,
                        asset_importer::ImportProjectAsset(request, cancelled, jobs));
        auto warnings = std::move(imported.warnings);
        if (!imported.cleanupDiagnostic.empty())
            warnings.push_back(std::move(imported.cleanupDiagnostic));
        const auto warningCount = warnings.size();
        auto feedback = warningCount == 0
                            ? std::string{"Asset import published."}
                            : "Asset import published (" + std::to_string(warningCount) +
                                  (warningCount == 1 ? " warning)." : " warnings).");
        return Result<WriteResult>::Ok(
            {.feedback = std::move(feedback), .artifacts = {}, .warnings = std::move(warnings)});
    });
}

auto ProjectAssets::CreateFolder(const std::filesystem::path& contentRelativePath) -> Result<void> {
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
    for (const auto& component : contentRelativePath) {
        DUCT_TRY_ASSIGN(auto name, io::PathToUtf8(component));
        DUCT_TRY(asset_database::ValidateContentName(name));
    }
    return SubmitWrite([root, relative](const std::atomic_bool& cancelled) -> Result<WriteResult> {
        DUCT_TRY_ASSIGN(auto writer, asset_database::WriteSession::Begin(root));
        const std::array folders{relative};
        DUCT_TRY_ASSIGN(auto committed, writer->Commit({}, cancelled, folders));
        return Result<WriteResult>::Ok({committed.cleanupDiagnostic.empty()
                                            ? "Folder created."
                                            : committed.cleanupDiagnostic});
    });
}

auto ProjectAssets::ValidateFolderTrashDocuments(const std::filesystem::path& folder) const
    -> Result<void> {
    const auto absolute = (project_->contentRoot / folder).lexically_normal();
    if (!project_->defaultScene.empty() &&
        FolderContainsPath(absolute, project_->contentRoot / project_->defaultScene))
        return Result<void>::Err(
            ErrorCode::InvalidState,
            (project_->contentRoot / project_->defaultScene).lexically_normal() == absolute
                ? "Cannot delete the configured default scene"
                : "Folder contains the configured default scene",
            ErrorSubsystem::Editor);
    if (documents_) {
        for (const auto handle : documents_->DocumentHandles()) {
            DUCT_TRY_ASSIGN(auto document, documents_->Get(handle));
            const auto source = document->SourcePath();
            if (!source)
                continue;
            const auto documentPath =
                (source->is_absolute() ? *source : project_->contentRoot / *source)
                    .lexically_normal();
            if (!FolderContainsPath(absolute, documentPath))
                continue;
            return Result<void>::Err(ErrorCode::InvalidState,
                                     documentPath == absolute
                                         ? "Close this document before deleting it"
                                         : "Close documents in this folder before deleting it",
                                     ErrorSubsystem::Editor);
        }
    }
    return Result<void>::Ok();
}

auto ProjectAssets::CollectFolderRenameDocuments(const std::filesystem::path& folder,
                                                 const std::filesystem::path& destinationFolder)
    -> Result<void> {
    pendingDocumentRelocations_.clear();
    pendingDefaultScene_.clear();
    pendingFolderRelocation_ = false;
    const auto absolute = (project_->contentRoot / folder).lexically_normal();
    const auto destination = (project_->contentRoot / destinationFolder).lexically_normal();
    if (documents_) {
        for (const auto handle : documents_->DocumentHandles()) {
            DUCT_TRY_ASSIGN(auto document, documents_->Get(handle));
            const auto source = document->SourcePath();
            if (!source)
                continue;
            const auto current = source->is_absolute() ? *source : project_->contentRoot / *source;
            if (!FolderContainsPath(absolute, current))
                continue;
            auto* scene = dynamic_cast<SceneDocument*>(document);
            if (scene == nullptr)
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Folder rename found an open document it cannot relocate",
                                         ErrorSubsystem::Editor);
            DUCT_TRY_ASSIGN(auto revision, scene->SourceRevision());
            const auto relative = current.lexically_relative(absolute);
            const auto nextAbsolute =
                (relative.empty() || relative == ".") ? destination : destination / relative;
            const auto nextRelative = nextAbsolute.lexically_relative(project_->contentRoot);
            pendingDocumentRelocations_.push_back({.handle = handle,
                                                   .previousId = document->Id(),
                                                   .nextAbsolute = nextAbsolute,
                                                   .nextProjectRelative = nextRelative,
                                                   .revision = std::move(revision)});
        }
    }
    if (!project_->defaultScene.empty() &&
        FolderContainsPath(absolute, project_->contentRoot / project_->defaultScene)) {
        const auto relative =
            (project_->contentRoot / project_->defaultScene).lexically_relative(absolute);
        pendingDefaultScene_ =
            ((relative.empty() || relative == ".") ? destination : destination / relative)
                .lexically_relative(project_->contentRoot);
    }
    pendingFolderRelocation_ = true;
    return Result<void>::Ok();
}

auto ProjectAssets::ApplyPendingFolderRelocation() -> Result<void> {
    if (!pendingFolderRelocation_)
        return Result<void>::Ok();
    pendingFolderRelocation_ = false;
    if (!pendingDefaultScene_.empty() && project_)
        project_->defaultScene = pendingDefaultScene_;
    pendingDefaultScene_.clear();
    if (!documents_) {
        pendingDocumentRelocations_.clear();
        return Result<void>::Ok();
    }
    for (const auto& item : pendingDocumentRelocations_) {
        auto document = documents_->Get(item.handle);
        if (document.IsErr())
            continue;
        auto* scene = dynamic_cast<SceneDocument*>(document.Unwrap());
        if (scene == nullptr)
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Folder rename cannot relocate a non-scene document",
                                     ErrorSubsystem::Editor);
        DUCT_TRY(scene->RelocateProjectSource(item.nextAbsolute, item.nextProjectRelative));
        DUCT_TRY(documents_->RefreshDocumentIdentity(item.handle, item.previousId));
    }
    pendingDocumentRelocations_.clear();
    return Result<void>::Ok();
}

auto ProjectAssets::RenameFolder(
    const std::filesystem::path& contentRelativeFolder, std::string_view newName,
    const std::function<void(asset_database::CommitStage, std::size_t)>& observe) -> Result<void> {
    if (!project_ || IsScanning())
        return Result<void>::Err(ErrorCode::InvalidState, "Folder rename requires an idle project",
                                 ErrorSubsystem::Editor);
    if (contentRelativeFolder.empty())
        return Result<void>::Err(ErrorCode::InvalidPath, "Content root cannot be renamed",
                                 ErrorSubsystem::Editor);
    if (contentRelativeFolder.is_absolute() || contentRelativeFolder.has_root_name() ||
        std::ranges::any_of(contentRelativeFolder,
                            [](const auto& part) { return part == ".." || part == "."; }))
        return Result<void>::Err(ErrorCode::InvalidPath, "Folder must belong to project Content",
                                 ErrorSubsystem::Editor);
    DUCT_TRY(asset_database::ValidateContentName(newName));
    DUCT_TRY_ASSIGN(auto namePath, io::PathFromUtf8(std::string(newName)));
    const auto destinationFolder =
        (contentRelativeFolder.parent_path() / namePath).lexically_normal();
    pendingFolderRelocation_ = false;
    pendingDocumentRelocations_.clear();
    pendingDefaultScene_.clear();
    DUCT_TRY(CollectFolderRenameDocuments(contentRelativeFolder, destinationFolder));
    asset_importer::ProjectAssetFolderRenameRequest request{
        project_->projectRoot, project_->contentRoot,
        (project_->contentRoot / contentRelativeFolder).lexically_relative(project_->projectRoot),
        std::string(newName)};
    if (!pendingDefaultScene_.empty()) {
        if (project_->projectPath.empty()) {
            pendingFolderRelocation_ = false;
            pendingDocumentRelocations_.clear();
            pendingDefaultScene_.clear();
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Folder rename cannot rewrite defaultScene without a project manifest",
                ErrorSubsystem::Editor);
        }
        request.projectManifestRelativePath =
            project_->projectPath.lexically_relative(project_->projectRoot);
        request.relocatedDefaultScene = pendingDefaultScene_;
        request.expectedProjectId = project_->id;
    }
    auto submitted =
        SubmitWrite([request, observe](const std::atomic_bool& cancelled) -> Result<WriteResult> {
            DUCT_TRY_ASSIGN(auto renamed,
                            asset_importer::RenameProjectFolder(request, cancelled, {}, observe));
            std::string feedback = "Folder renamed.";
            if (renamed.unregisteredFileCount > 0)
                feedback += " " + std::to_string(renamed.unregisteredFileCount) +
                            " unregistered files moved.";
            if (!renamed.cleanupDiagnostic.empty())
                feedback += " " + renamed.cleanupDiagnostic;
            return Result<WriteResult>::Ok({std::move(feedback)});
        });
    if (submitted.IsErr()) {
        pendingFolderRelocation_ = false;
        pendingDocumentRelocations_.clear();
        pendingDefaultScene_.clear();
    }
    return submitted;
}

auto ProjectAssets::RegisterAuthoredSource(const std::filesystem::path& source) -> Result<void> {
    if (!project_)
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Authored source registration requires an open project",
                                 ErrorSubsystem::Editor);
    std::error_code ec;
    const auto requested = source.is_absolute() ? source : project_->contentRoot / source;
    const auto absolute = std::filesystem::weakly_canonical(requested, ec);
    if (ec)
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "Authored source path is unavailable: " + ec.message(),
                                 ErrorSubsystem::Editor);
    const auto contentRelative = absolute.lexically_relative(project_->contentRoot);
    if (contentRelative.empty() || contentRelative.is_absolute() || contentRelative == "." ||
        std::ranges::any_of(contentRelative, [](const auto& part) { return part == ".."; }))
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "Authored source must belong to project Content",
                                 ErrorSubsystem::Editor);
    auto extension = absolute.extension().string();
    std::ranges::transform(extension, extension.begin(), [](unsigned char value) {
        return static_cast<char>(std::tolower(value));
    });
    if (extension != ".ductscene")
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Authored source registration requires a .ductscene file",
                                 ErrorSubsystem::Editor);
    const bool exists = std::filesystem::is_regular_file(absolute, ec);
    if (ec || !exists)
        return Result<void>::Err(ErrorCode::FileNotFound, "Authored source file is missing",
                                 ErrorSubsystem::Editor);
    const bool hasMeta = std::filesystem::exists(asset_database::SourceMetaPathFor(absolute), ec);
    if (ec)
        return Result<void>::Err(ErrorCode::InvalidPath, ec.message(), ErrorSubsystem::Editor);
    if (hasMeta) {
        DUCT_TRY_ASSIGN(auto meta, asset_database::LoadSourceMeta(absolute));
        if (meta.assetId.IsNull())
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Authored source sidecar has a null AssetId",
                                     ErrorSubsystem::Editor);
        return Result<void>::Ok();
    }
    DUCT_TRY(ValidateWriteAdmission());
    std::error_code writeEc;
    const bool stillPresent = std::filesystem::is_regular_file(absolute, writeEc);
    if (writeEc || !stillPresent)
        return Result<void>::Err(ErrorCode::FileNotFound, "Authored source file is missing",
                                 ErrorSubsystem::Editor);
    DUCT_TRY_ASSIGN(auto writer, asset_database::WriteSession::Begin(project_->projectRoot));
    const auto sidecarRelative =
        asset_database::SourceMetaPathFor(absolute.lexically_relative(project_->projectRoot));
    DUCT_TRY_ASSIGN(auto sidecarHash, writer->CaptureBeforeHash(sidecarRelative));
    if (!sidecarHash.empty()) {
        DUCT_TRY_ASSIGN(auto existing, asset_database::LoadSourceMeta(absolute));
        if (existing.assetId.IsNull())
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Authored source sidecar has a null AssetId",
                                     ErrorSubsystem::Editor);
        if (existing.imported || !existing.subassets.empty())
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Native scene identity cannot own imported subassets",
                                     ErrorSubsystem::Editor);
        return Result<void>::Ok();
    }
    asset_database::SourceMeta meta;
    meta.assetId = core::GenerateAssetIdV4();
    DUCT_TRY_ASSIGN(auto sidecar, asset_database::SerializeSourceMeta(meta));
    const std::array updates{
        asset_database::FileUpdate{sidecarRelative, std::move(sidecar), {}, {}}};
    std::atomic_bool cancelled = false;
    DUCT_TRY_ASSIGN(auto committed, writer->Commit(updates, cancelled));
    if (!committed.cleanupDiagnostic.empty())
        diagnostic_ = std::move(committed.cleanupDiagnostic);
    writer.reset();
    return Refresh();
}

auto ProjectAssets::ValidateWriteAdmission() const -> Result<void> {
    if (!project_ || IsScanning() || writeAdmission_ != AssetWriteAdmission::Healthy)
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Asset write requires an idle, recovered project",
                                 ErrorSubsystem::Editor);
    return Result<void>::Ok();
}

void ProjectAssets::NotifyAuthoredSourceCommitted(std::string cleanupDiagnostic) {
    receipt_ = {.operationId = nextOperationId_++,
                .sessionEpoch = epoch_,
                .commitState = AssetCommitState::Committed,
                .writeDiagnostic = std::move(cleanupDiagnostic)};
    auto refreshed = Refresh();
    if (refreshed.IsErr()) {
        receipt_.terminal = true;
        receipt_.catalogState = AssetCatalogState::Failed;
        AssignReceiptCatalogError(receipt_, refreshed.GetError());
        diagnostic_ = "Scene saved. Catalog refresh failed: " + receipt_.catalogDiagnostic;
    } else if (operation_) {
        operation_->receipt = receipt_;
    }
}

auto ProjectAssets::SubmitWrite(std::function<Result<WriteResult>(const std::atomic_bool&)> write,
                                bool blockScene, std::shared_ptr<AssetOperationReceipt> completion)
    -> Result<void> {
    DUCT_TRY(ValidateWriteAdmission());
    auto operation = std::make_shared<Operation>();
    operation->epoch = epoch_;
    operation->receipt.operationId = nextOperationId_++;
    operation->receipt.sessionEpoch = epoch_;
    const auto submittedReceipt = operation->receipt;
    operation->completion = std::move(completion);
    const asset_database::CatalogQuery query{project_->projectRoot, project_->contentRoot};
    DUCT_TRY_ASSIGN(
        auto submitted,
        jobs_->Submit(jobs::JobDesc{
            .body =
                [operation, write = std::move(write), query](jobs::JobContext&) {
                    auto result = [&]() -> Result<ProjectAssetSnapshot> {
                        Result<WriteResult> written = [&]() -> Result<WriteResult> {
                            try {
                                return write(operation->cancelled);
                            } catch (const std::exception& error) {
                                return Result<WriteResult>::Err(
                                    ErrorCode::InvalidState, error.what(), ErrorSubsystem::Editor);
                            } catch (...) {
                                return Result<WriteResult>::Err(ErrorCode::InvalidState,
                                                                "Asset write interrupted",
                                                                ErrorSubsystem::Editor);
                            }
                        }();
                        if (written.IsErr()) {
                            AssignReceiptWriteError(operation->receipt, written.GetError());
                            std::error_code ec;
                            const bool journal = std::filesystem::exists(
                                query.projectRoot / ".duct/asset-transaction.json", ec);
                            if (journal || ec)
                                operation->receipt.commitState = AssetCommitState::RecoveryRequired;
                            return Result<ProjectAssetSnapshot>::Err(
                                std::move(written).TakeError());
                        }
                        operation->receipt.commitState = AssetCommitState::Committed;
                        auto output = std::move(written).Unwrap();
                        operation->feedback = std::move(output.feedback);
                        operation->receipt.artifacts = std::move(output.artifacts);
                        operation->receipt.warnings = std::move(output.warnings);
                        return QuerySnapshot(query, operation->cancelled);
                    }();
                    std::scoped_lock lock(operation->mutex);
                    operation->result.emplace(std::move(result));
                },
            .debugName = "Editor.ProjectAssetWrite",
        }));
    counter_ = submitted;
    receipt_ = submittedReceipt;
    if (operation->completion)
        *operation->completion = submittedReceipt;
    operation_ = std::move(operation);
    sceneMutationBlocked_ = blockScene;
    diagnostic_ = "Processing asset operation...";
    return Result<void>::Ok();
}

auto ProjectAssets::ResolveSource(core::AssetId selectedId, bool allowTrashed) const
    -> Result<asset_database::CatalogRecord> {
    if (!project_ || IsScanning() || !snapshot_)
        return Result<asset_database::CatalogRecord>::Err(
            ErrorCode::InvalidState, "Asset operation requires an idle asset catalog",
            ErrorSubsystem::Editor);
    const auto& records = snapshot_->catalog.assets;
    const auto selected = std::ranges::find_if(records, [&](const auto& record) {
        return record.assetId && *record.assetId == selectedId;
    });
    if (selected == records.end())
        return Result<asset_database::CatalogRecord>::Err(
            ErrorCode::AssetNotFound, "Asset operation asset is no longer present",
            ErrorSubsystem::Editor);
    const auto source = std::ranges::find_if(records, [&](const auto& record) {
        return record.assetId == selected->sourceAssetId && record.subassetKey.empty();
    });
    if (source == records.end() || !source->assetId ||
        source->identity != asset_database::AssetIdentityState::Valid ||
        (source->presence != asset_database::AssetSourcePresence::Present &&
         !(allowTrashed && source->presence == asset_database::AssetSourcePresence::Trashed)))
        return Result<asset_database::CatalogRecord>::Err(
            ErrorCode::InvalidState, "Asset operation requires a valid source identity",
            ErrorSubsystem::Editor);
    return Result<asset_database::CatalogRecord>::Ok(*source);
}

auto ProjectAssets::Reimport(core::AssetId selectedId) -> Result<void> {
    DUCT_TRY_ASSIGN(auto source, ResolveSource(selectedId));
    DUCT_TRY_ASSIGN(auto path, io::PathFromUtf8(source.sourcePath));
    auto extension = path.extension().string();
    std::ranges::transform(extension, extension.begin(), [](unsigned char value) {
        return static_cast<char>(std::tolower(value));
    });
    if (extension != ".gltf" && extension != ".glb" && extension != ".hdr")
        return Result<void>::Err(ErrorCode::InvalidData, "Reimport requires an importable source",
                                 ErrorSubsystem::Editor);
    return ImportSource(project_->projectRoot / path, {}, source.assetId);
}

auto ProjectAssets::Move(core::AssetId selectedId,
                         const std::filesystem::path& contentRelativeDestination) -> Result<void> {
    DUCT_TRY_ASSIGN(auto source, ResolveSource(selectedId));
    if (contentRelativeDestination.is_absolute() || contentRelativeDestination.has_root_name())
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "Asset destination must be relative to Content",
                                 ErrorSubsystem::Editor);
    DUCT_TRY_ASSIGN(auto path, io::PathFromUtf8(source.sourcePath));
    const auto contentRelativeSource =
        (project_->projectRoot / path).lexically_relative(project_->contentRoot);
    pendingFolderRelocation_ = false;
    pendingDocumentRelocations_.clear();
    pendingDefaultScene_.clear();
    DUCT_TRY(CollectFolderRenameDocuments(contentRelativeSource, contentRelativeDestination));
    asset_importer::ProjectAssetMoveRequest request{
        project_->projectRoot, project_->contentRoot, path,
        (project_->contentRoot / contentRelativeDestination)
            .lexically_relative(project_->projectRoot),
        *source.assetId};
    if (!pendingDefaultScene_.empty()) {
        if (project_->projectPath.empty()) {
            pendingFolderRelocation_ = false;
            pendingDocumentRelocations_.clear();
            pendingDefaultScene_.clear();
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Asset move cannot rewrite defaultScene without a project manifest",
                ErrorSubsystem::Editor);
        }
        request.projectManifestRelativePath =
            project_->projectPath.lexically_relative(project_->projectRoot);
        request.relocatedDefaultScene = pendingDefaultScene_;
        request.expectedProjectId = project_->id;
    }
    auto submitted =
        SubmitWrite([request](const std::atomic_bool& cancelled) -> Result<WriteResult> {
            auto validate = [&](std::span<const std::filesystem::path> deletion) {
                return ValidateProjectAssetRemoval(request.projectRoot, request.contentRoot,
                                                   request.projectRoot / request.sourcePath, {}, {},
                                                   cancelled, deletion);
            };
            DUCT_TRY_ASSIGN(auto moved,
                            asset_importer::MoveProjectAsset(request, cancelled, validate));
            return Result<WriteResult>::Ok(
                {moved.cleanupDiagnostic.empty() ? "Asset relocated." : moved.cleanupDiagnostic});
        });
    if (submitted.IsErr()) {
        pendingFolderRelocation_ = false;
        pendingDocumentRelocations_.clear();
        pendingDefaultScene_.clear();
    }
    return submitted;
}

auto ProjectAssets::Trash(core::AssetId selectedId, const scene::World& sceneWorld,
                          core::TypeRegistry& types) -> Result<void> {
    DUCT_TRY_ASSIGN(auto source, ResolveSource(selectedId));
    DUCT_TRY_ASSIGN(auto path, io::PathFromUtf8(source.sourcePath));
    const auto contentRelativeSource =
        (project_->projectRoot / path).lexically_relative(project_->contentRoot);
    DUCT_TRY(ValidateFolderTrashDocuments(contentRelativeSource));
    scene::Serializer serializer(types);
    DUCT_TRY_ASSIGN(auto activeScene, serializer.Save(sceneWorld));
    asset_importer::ProjectAssetMoveRequest request{
        project_->projectRoot, project_->contentRoot, path, {}, *source.assetId};
    sceneMutationBlocked_ = true;
    auto submitted = SubmitWrite([request, activeScene = std::move(activeScene)](
                                     const std::atomic_bool& cancelled) -> Result<WriteResult> {
        auto validate = [&](std::span<const core::AssetId> ids,
                            std::span<const std::filesystem::path> deletion) {
            return ValidateProjectAssetRemoval(request.projectRoot, request.contentRoot,
                                               request.projectRoot / request.sourcePath, ids,
                                               activeScene, cancelled, deletion);
        };
        DUCT_TRY_ASSIGN(auto trashed,
                        asset_importer::TrashProjectAsset(request, validate, cancelled));
        return Result<WriteResult>::Ok({trashed.cleanupDiagnostic.empty()
                                            ? "Asset moved to Trash."
                                            : trashed.cleanupDiagnostic});
    });
    if (submitted.IsErr())
        sceneMutationBlocked_ = false;
    return submitted;
}

auto ProjectAssets::PreviewTrashFolder(const std::filesystem::path& contentRelativeFolder,
                                       const scene::World& sceneWorld, core::TypeRegistry& types,
                                       const std::filesystem::path& activeSceneSource)
    -> Result<std::uint64_t> {
    if (!project_ || IsScanning())
        return Result<std::uint64_t>::Err(ErrorCode::InvalidState,
                                          "Folder trash preview requires an idle project",
                                          ErrorSubsystem::Editor);
    if (contentRelativeFolder.empty())
        return Result<std::uint64_t>::Err(ErrorCode::InvalidPath, "Content root cannot be deleted",
                                          ErrorSubsystem::Editor);
    if (!FolderBelongsToContent(contentRelativeFolder))
        return Result<std::uint64_t>::Err(ErrorCode::InvalidPath,
                                          "Folder must belong to project Content",
                                          ErrorSubsystem::Editor);
    DUCT_TRY(ValidateFolderTrashDocuments(contentRelativeFolder));
    scene::Serializer serializer(types);
    DUCT_TRY_ASSIGN(auto activeScene, serializer.Save(sceneWorld));
    const asset_importer::ProjectAssetFolderTrashRequest request{
        project_->projectRoot, project_->contentRoot,
        (project_->contentRoot / contentRelativeFolder).lexically_relative(project_->projectRoot)};
    const auto activeSource = ResolveActiveSceneSource(*project_, activeSceneSource);
    auto operation = std::make_shared<Operation>();
    operation->epoch = epoch_;
    const auto requestId = nextOperationId_++;
    operation->previewRequestId = requestId;
    DUCT_TRY_ASSIGN(
        auto submitted,
        jobs_->Submit(jobs::JobDesc{
            .body =
                [operation, request, activeScene = std::move(activeScene),
                 activeSource](jobs::JobContext&) {
                    auto result = [&]() -> Result<FolderTrashPreview> {
                        const auto& cancelled = operation->cancelled;
                        DUCT_TRY_ASSIGN(auto reader,
                                        asset_database::ReadSession::Begin(request.projectRoot));
                        DUCT_TRY_ASSIGN(auto plan, asset_importer::CollectProjectFolderTrash(
                                                       request, cancelled));
                        std::vector<core::AssetId> identities;
                        for (const auto& source : plan.sources)
                            identities.insert(identities.end(), source.identities.begin(),
                                              source.identities.end());
                        const std::array deletion{plan.folder};
                        DUCT_TRY(ValidateProjectAssetRemoval(
                            request.projectRoot, request.contentRoot, plan.folder, identities,
                            activeScene, cancelled, deletion, activeSource));
                        FolderTrashPreview preview;
                        DUCT_TRY_ASSIGN(preview.folderName,
                                        io::PathToUtf8(request.folderPath.filename()));
                        for (const auto& source : plan.sources) {
                            FolderTrashPreviewEntry entry;
                            entry.sourceId = source.sourceId;
                            DUCT_TRY_ASSIGN(entry.sourcePath,
                                            io::PathToGenericUtf8(source.sourcePath));
                            entry.typeName = FolderTrashTypeName(source.sourcePath);
                            preview.entries.push_back(std::move(entry));
                        }
                        DUCT_TRY(reader->ValidatePublication());
                        return Result<FolderTrashPreview>::Ok(std::move(preview));
                    }();
                    std::scoped_lock lock(operation->mutex);
                    operation->previewResult.emplace(std::move(result));
                },
            .debugName = "Editor.ProjectFolderTrashPreview",
        }));
    counter_ = submitted;
    operation_ = std::move(operation);
    trashPreview_.reset();
    diagnostic_ = "Preparing folder deletion...";
    return Result<std::uint64_t>::Ok(requestId);
}

void ProjectAssets::CancelTrashPreview(std::uint64_t requestId) noexcept {
    if (operation_ && operation_->previewRequestId == requestId)
        operation_->cancelled.store(true, std::memory_order_release);
    if (trashPreview_ && trashPreview_->requestId == requestId)
        trashPreview_.reset();
}

auto ProjectAssets::TrashFolder(const std::filesystem::path& contentRelativeFolder,
                                const scene::World& sceneWorld, core::TypeRegistry& types,
                                const std::filesystem::path& activeSceneSource) -> Result<void> {
    if (!project_ || IsScanning())
        return Result<void>::Err(ErrorCode::InvalidState, "Folder trash requires an idle project",
                                 ErrorSubsystem::Editor);
    if (contentRelativeFolder.empty())
        return Result<void>::Err(ErrorCode::InvalidPath, "Content root cannot be deleted",
                                 ErrorSubsystem::Editor);
    if (!FolderBelongsToContent(contentRelativeFolder))
        return Result<void>::Err(ErrorCode::InvalidPath, "Folder must belong to project Content",
                                 ErrorSubsystem::Editor);
    DUCT_TRY(ValidateFolderTrashDocuments(contentRelativeFolder));
    scene::Serializer serializer(types);
    DUCT_TRY_ASSIGN(auto activeScene, serializer.Save(sceneWorld));
    const asset_importer::ProjectAssetFolderTrashRequest request{
        project_->projectRoot, project_->contentRoot,
        (project_->contentRoot / contentRelativeFolder).lexically_relative(project_->projectRoot)};
    const auto activeSource = ResolveActiveSceneSource(*project_, activeSceneSource);
    sceneMutationBlocked_ = true;
    auto submitted = SubmitWrite([request, activeScene = std::move(activeScene), activeSource](
                                     const std::atomic_bool& cancelled) -> Result<WriteResult> {
        auto validate = [&](std::span<const core::AssetId> ids,
                            std::span<const std::filesystem::path> deletionSet) {
            return ValidateProjectAssetRemoval(
                request.projectRoot, request.contentRoot,
                deletionSet.empty() ? request.projectRoot / request.folderPath
                                    : deletionSet.front(),
                ids, activeScene, cancelled, deletionSet, activeSource);
        };
        DUCT_TRY_ASSIGN(auto trashed,
                        asset_importer::TrashProjectFolder(request, validate, cancelled));
        return Result<WriteResult>::Ok({trashed.cleanupDiagnostic.empty()
                                            ? "Folder moved to Trash."
                                            : trashed.cleanupDiagnostic});
    });
    if (submitted.IsErr())
        sceneMutationBlocked_ = false;
    return submitted;
}

auto ProjectAssets::Restore(core::AssetId selectedId) -> Result<void> {
    DUCT_TRY_ASSIGN(auto source, ResolveSource(selectedId, true));
    if (source.presence != asset_database::AssetSourcePresence::Trashed)
        return Result<void>::Err(ErrorCode::InvalidState, "Asset is not in Trash",
                                 ErrorSubsystem::Editor);
    const auto root = project_->projectRoot;
    const auto content = project_->contentRoot;
    const auto id = *source.assetId;
    return SubmitWrite([root, content,
                        id](const std::atomic_bool& cancelled) -> Result<WriteResult> {
        DUCT_TRY_ASSIGN(auto restored,
                        asset_importer::RestoreProjectAsset(root, content, id, cancelled));
        return Result<WriteResult>::Ok(
            {restored.cleanupDiagnostic.empty() ? "Asset restored." : restored.cleanupDiagnostic});
    });
}

auto ProjectAssets::AdoptCatalog(ProjectAssetSnapshot& snapshot,
                                 std::span<const resource::ManifestEntry> expected)
    -> Result<void> {
    if (!registry_)
        return Result<void>::Ok();
    // A published bake is one adoption unit: validate all versions before changing any locator.
    if (!expected.empty()) {
        std::vector<resource::AssetManifest> manifests;
        for (const auto& entry : expected) {
            const auto record =
                std::ranges::find_if(snapshot.catalog.assets, [&](const auto& item) {
                    return item.assetId == entry.assetId;
                });
            if (record == snapshot.catalog.assets.end() ||
                record->identity != asset_database::AssetIdentityState::Valid ||
                record->presence != asset_database::AssetSourcePresence::Present ||
                record->artifactState != asset_database::AssetArtifactState::Recorded ||
                record->inputState != asset_database::AssetInputState::Current ||
                !record->artifact || record->artifact->artifactId != entry.artifactId ||
                record->artifact->latestOutputPath != entry.path)
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "Published bake is not the expected current catalog artifact",
                    ErrorSubsystem::Editor);
            resource::AssetManifest manifest;
            manifest.assets.push_back(entry);
            manifests.push_back(std::move(manifest));
        }
        DUCT_TRY_ASSIGN(auto mounted, resource::MountAssetManifests(manifests, *registry_,
                                                                    {virtualRoot_, true, true}));
        for (const auto& asset : mounted.assets) {
            if (asset.action == resource::ManifestMountAction::Registered)
                registeredAssets_.push_back(asset.assetId);
            else if (asset.action == resource::ManifestMountAction::Rebound)
                snapshot.reboundAssets.push_back(asset.assetId);
        }
    }
    std::map<std::string, std::vector<asset_database::CatalogRecord*>> groups;
    for (auto& asset : snapshot.catalog.assets) {
        if (asset.sourceAssetId && asset.presence != asset_database::AssetSourcePresence::Trashed)
            groups[core::FormatGuid(*asset.sourceAssetId)].push_back(&asset);
    }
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
            if (entry.kind == duct::resource::asset_kind_ids::kMesh)
                manifest.rootMeshAssetId = entry.assetId;
        }
        if (!ready)
            continue;
        auto mounted =
            resource::MountAssetManifest(manifest, *registry_, {virtualRoot_, true, true});
        if (mounted.IsErr()) {
            for (auto* record : records) {
                record->diagnostic =
                    "Runtime registration failed: " + std::string(mounted.GetError().Message());
            }
            continue;
        }
        for (const auto& asset : mounted.Unwrap().assets) {
            if (asset.action == resource::ManifestMountAction::Registered) {
                registeredAssets_.push_back(asset.assetId);
            } else if (asset.action == resource::ManifestMountAction::Rebound) {
                snapshot.reboundAssets.push_back(asset.assetId);
            }
        }
    }
    return Result<void>::Ok();
}

auto ProjectAssets::Refresh() -> Result<void> {
    if (!project_ || jobs_ == nullptr || IsScanning() ||
        revision_ == std::numeric_limits<std::uint64_t>::max()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Asset refresh requires an idle open project session",
                                 ErrorSubsystem::Editor);
    }
    const bool resumeRecovery = writeAdmission_ == AssetWriteAdmission::RecoveryRequired;
    if (resumeRecovery)
        writeAdmission_ = AssetWriteAdmission::Recovering;
    auto operation = std::make_shared<Operation>();
    operation->epoch = epoch_;
    const asset_database::CatalogQuery query{project_->projectRoot, project_->contentRoot};
    auto submitted = jobs_->Submit(jobs::JobDesc{
        .body =
            [operation, query](jobs::JobContext&) {
                auto result = [&]() -> Result<ProjectAssetSnapshot> {
                    std::error_code ec;
                    const bool recoveryRequired = std::filesystem::exists(
                        query.projectRoot / ".duct/asset-transaction.json", ec);
                    if (ec) {
                        return Result<ProjectAssetSnapshot>::Err(
                            ErrorCode::InvalidPath,
                            "Cannot inspect asset recovery state: " + ec.message(),
                            ErrorSubsystem::Tooling);
                    }
                    if (operation->cancelled.load()) {
                        return Result<ProjectAssetSnapshot>::Err(ErrorCode::OperationCancelled,
                                                                 "Asset query cancelled",
                                                                 ErrorSubsystem::Tooling);
                    }
                    if (recoveryRequired) {
                        auto recovered = asset_database::WriteSession::Begin(query.projectRoot);
                        if (recovered.IsErr()) {
                            return Result<ProjectAssetSnapshot>::Err(
                                std::move(recovered).TakeError());
                        }
                    }
                    return QuerySnapshot(query, operation->cancelled);
                }();
                std::scoped_lock lock(operation->mutex);
                operation->result.emplace(std::move(result));
            },
        .debugName = "Editor.ProjectAssetQuery",
    });
    if (submitted.IsErr()) {
        if (resumeRecovery)
            writeAdmission_ = AssetWriteAdmission::RecoveryRequired;
        diagnostic_ = std::string(submitted.GetError().Message());
        return Result<void>::Err(std::move(submitted).TakeError());
    }
    counter_ = submitted.Unwrap();
    operation_ = std::move(operation);
    diagnostic_ = "Reading project assets...";
    return Result<void>::Ok();
}

auto ProjectAssets::CompleteInitialQuery() -> Result<void> {
    if (!project_ || !operation_ || snapshot_ || revision_ != 0) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Initial asset query requires an unpublished project session",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY(jobs_->Wait(counter_));
    return Poll();
}

auto ProjectAssets::Poll() -> Result<void> {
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
    const auto finish = [&](Result<void> result) {
        if (operation->completion) {
            receipt_.terminal = true;
            if (result.IsErr()) {
                receipt_.catalogState = AssetCatalogState::Failed;
                if (!receipt_.catalogError)
                    AssignReceiptCatalogError(receipt_, result.GetError());
            }
            *operation->completion = receipt_;
        }
        return result;
    };
    sceneMutationBlocked_ = false;
    auto waited = jobs_->Wait(counter_);
    counter_ = {};
    if (waited.IsErr()) {
        diagnostic_ = std::string(waited.GetError().Message());
        return finish(Result<void>::Err(std::move(waited).TakeError()));
    }
    if (!project_ || operation->epoch != epoch_ ||
        (operation->cancelled.load() && operation->receipt.operationId == 0)) {
        return finish(Result<void>::Ok());
    }
    std::scoped_lock lock(operation->mutex);
    if (operation->previewRequestId != 0) {
        FolderTrashPreviewResult preview;
        preview.requestId = operation->previewRequestId;
        preview.sessionEpoch = operation->epoch;
        if (!operation->previewResult)
            preview.error = "Folder preview completed without a result";
        else if (operation->previewResult->IsErr())
            preview.error = std::string(operation->previewResult->GetError().Message());
        else
            preview.preview = std::move(*operation->previewResult).Unwrap();
        diagnostic_ = preview.error;
        trashPreview_ = std::move(preview);
        return finish(Result<void>::Ok());
    }
    if (operation->receipt.operationId != 0) {
        receipt_ = operation->receipt;
        receipt_.terminal = true;
        if (receipt_.commitState == AssetCommitState::RecoveryRequired)
            writeAdmission_ = AssetWriteAdmission::RecoveryRequired;
    }
    if (pendingFolderRelocation_) {
        if (receipt_.commitState == AssetCommitState::Committed) {
            auto relocated = ApplyPendingFolderRelocation();
            if (relocated.IsErr()) {
                pendingFolderRelocation_ = false;
                pendingDocumentRelocations_.clear();
                pendingDefaultScene_.clear();
                diagnostic_ = std::string(relocated.GetError().Message());
                return finish(std::move(relocated));
            }
        } else {
            pendingFolderRelocation_ = false;
            pendingDocumentRelocations_.clear();
            pendingDefaultScene_.clear();
        }
    }
    if (!operation->result) {
        diagnostic_ = "Asset query completed without a result.";
        return finish(
            Result<void>::Err(ErrorCode::InvalidState, diagnostic_, ErrorSubsystem::Editor));
    }
    if (operation->result->IsErr()) {
        diagnostic_ = std::string(operation->result->GetError().Message());
        if (operation->receipt.operationId != 0) {
            receipt_.catalogState = AssetCatalogState::Failed;
            if (receipt_.commitState == AssetCommitState::Committed) {
                AssignReceiptCatalogError(receipt_, operation->result->GetError());
                diagnostic_ = "Asset operation committed. Catalog refresh failed: " + diagnostic_;
            }
            sceneMutationBlocked_ = receipt_.commitState == AssetCommitState::RecoveryRequired;
            if (receipt_.commitState == AssetCommitState::RecoveryRequired)
                writeAdmission_ = AssetWriteAdmission::RecoveryRequired;
        } else if (writeAdmission_ == AssetWriteAdmission::Recovering) {
            writeAdmission_ = AssetWriteAdmission::RecoveryRequired;
        }
        return finish(Result<void>::Err(std::move(*operation->result).TakeError()));
    }
    auto next = std::make_shared<ProjectAssetSnapshot>(std::move(*operation->result).Unwrap());
    next->projectId = project_->id;
    next->sessionEpoch = epoch_;
    next->revision = ++revision_;
    auto adopted = AdoptCatalog(*next, operation->receipt.artifacts);
    if (adopted.IsErr()) {
        diagnostic_ = std::string(adopted.GetError().Message());
        if (operation->receipt.operationId != 0) {
            receipt_.catalogState = AssetCatalogState::Failed;
            AssignReceiptCatalogError(receipt_, adopted.GetError());
            diagnostic_ = "Asset operation committed. Catalog publication failed: " + diagnostic_;
        }
        if (writeAdmission_ == AssetWriteAdmission::Recovering)
            writeAdmission_ = AssetWriteAdmission::RecoveryRequired;
        return finish(std::move(adopted));
    }
    if (operation->receipt.operationId != 0) {
        receipt_.catalogState = AssetCatalogState::Published;
        receipt_.catalogRevision = next->revision;
    }
    if (writeAdmission_ == AssetWriteAdmission::Recovering ||
        (operation->receipt.operationId == 0 &&
         writeAdmission_ == AssetWriteAdmission::RecoveryRequired))
        writeAdmission_ = AssetWriteAdmission::Healthy;
    diagnostic_ = next->catalog.indexDiagnostic;
    if (diagnostic_.empty())
        diagnostic_ = operation->feedback;
    if (operation->receipt.operationId == 0 && !next->catalog.indexDiagnostic.empty()) {
        DUCT_LOG_ERROR(log::Category{"AssetBrowser"}, "%s", next->catalog.indexDiagnostic.c_str());
    }
    snapshot_ = std::move(next);
    return finish(Result<void>::Ok());
}

void ProjectAssets::CancelOperation(std::uint64_t operationId) noexcept {
    if (operation_ && operation_->receipt.operationId == operationId)
        operation_->cancelled.store(true, std::memory_order_release);
}

void ProjectAssets::Close() noexcept {
    trashPreview_.reset();
    receipt_ = {};
    writeAdmission_ = AssetWriteAdmission::Healthy;
    documents_ = nullptr;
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
        if (operation_->completion) {
            *operation_->completion = operation_->receipt;
            operation_->completion->terminal = true;
            operation_->completion->catalogState = AssetCatalogState::Failed;
            AssignReceiptCatalogError(*operation_->completion,
                                      Error{ErrorCode::OperationCancelled,
                                            "Asset session closed before adoption",
                                            ErrorSubsystem::Editor});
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
    pendingFolderRelocation_ = false;
    pendingDocumentRelocations_.clear();
    pendingDefaultScene_.clear();
}

} // namespace duct::editor
