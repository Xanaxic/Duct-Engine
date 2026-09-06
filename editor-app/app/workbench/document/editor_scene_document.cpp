#include "editor_scene_document.h"
#include "editor-app/app/product/editor_project_assets.h"
#include "engine/core/io/path_codec.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/hash/sha256.h"
#include "engine/scene/scene_serializer.h"
#include "engine/ui/editor_framework/editor_document_id.h"
#include "engine/ui/editor_framework/editor_document_types.h"

#include <utility>
#include "tools/asset_database/asset_database.h"

namespace duct::editor {

namespace {

[[nodiscard]] auto DisplayNameForSource(const EditorSceneDocumentSource& source) -> std::string {
    if (!source.suggestedName.empty()) {
        return source.suggestedName;
    }
    if (!source.projectRelativePath.empty()) {
        return source.projectRelativePath.filename().string();
    }
    if (!source.absolutePath.empty()) {
        return source.absolutePath.filename().string();
    }
    return "Untitled.ductscene";
}

} // namespace

auto EditorSceneDocument::BuildDocumentIdForSource(const EditorSceneDocumentSource& source,
                                                   std::uint64_t transientHandle)
    -> Result<editor_framework::EditorDocumentId> {
    using editor_framework::EditorDocumentId;
    using editor_framework::EditorDocumentType;

    switch (source.kind) {
    case EditorSceneDocumentSourceKind::Unsaved: {
        auto id = EditorDocumentId::FromTransient(EditorDocumentType::Scene, transientHandle);
        if (auto valid = id.Validate(); valid.IsErr()) {
            return duct::PropagateError(std::move(valid).TakeError(),
                                        "EditorSceneDocument unsaved id");
        }
        return Result<EditorDocumentId>::Ok(std::move(id));
    }

    case EditorSceneDocumentSourceKind::ProjectSceneFile: {
        const auto relative = source.projectRelativePath.generic_string();
        auto id = EditorDocumentId::FromRelativePath(EditorDocumentType::Scene, relative);
        if (auto valid = id.Validate(); valid.IsErr()) {
            return duct::PropagateError(std::move(valid).TakeError(),
                                        "EditorSceneDocument project id");
        }
        return Result<EditorDocumentId>::Ok(std::move(id));
    }

    case EditorSceneDocumentSourceKind::ExternalSceneFile: {
        auto id = EditorDocumentId::FromExternalPath(EditorDocumentType::Scene,
                                                     source.absolutePath.string());
        if (auto valid = id.Validate(); valid.IsErr()) {
            return duct::PropagateError(std::move(valid).TakeError(),
                                        "EditorSceneDocument external id");
        }
        return Result<EditorDocumentId>::Ok(std::move(id));
    }
    }

    return Result<EditorDocumentId>::Err(ErrorCode::InvalidData,
                                         "EditorSceneDocument: unknown source kind",
                                         duct::ErrorSubsystem::Editor);
}

auto EditorSceneDocument::Create(EditorSceneDocumentSource source, scene::SceneWorld& world,
                                 const scene::SceneSerializer& serializer,
                                 editor_framework::EditorCommandStack& commandStack,
                                 std::optional<std::filesystem::path> projectContentRoot,
                                 std::uint64_t transientHandle, bool requiresInitialSave,
                                 std::optional<std::filesystem::path> projectRoot,
                                 EditorProjectAssets* projectAssets)
    -> Result<std::unique_ptr<EditorSceneDocument>> {
    if (source.kind == EditorSceneDocumentSourceKind::ProjectSceneFile) {
        std::error_code ec;
        const bool exists = std::filesystem::exists(asset_database::SourceMetaPathFor(source.absolutePath), ec);
        if (ec)
            return Result<std::unique_ptr<EditorSceneDocument>>::Err(ErrorCode::InvalidPath,
                ec.message(), ErrorSubsystem::Editor);
        if (exists) {
            DUCT_TRY_ASSIGN(auto metadata, asset_database::LoadSourceMeta(source.absolutePath));
            source.sourceAssetId = metadata.assetId;
        }
    }
    auto id = BuildDocumentIdForSource(source, transientHandle);
    if (id.IsErr()) {
        return Result<std::unique_ptr<EditorSceneDocument>>::Err(std::move(id).TakeError());
    }

    auto displayName = DisplayNameForSource(source);
    auto document = std::unique_ptr<EditorSceneDocument>(new EditorSceneDocument(
        std::move(id).Unwrap(), std::move(source), std::move(displayName), world, serializer,
        commandStack, std::move(projectContentRoot), requiresInitialSave));
    document->projectRoot_ = std::move(projectRoot);
    document->projectAssets_ = projectAssets;
    return Result<std::unique_ptr<EditorSceneDocument>>::Ok(std::move(document));
}

EditorSceneDocument::EditorSceneDocument(editor_framework::EditorDocumentId id,
                                         EditorSceneDocumentSource source, std::string displayName,
                                         scene::SceneWorld& world,
                                         const scene::SceneSerializer& serializer,
                                         editor_framework::EditorCommandStack& commandStack,
                                         std::optional<std::filesystem::path> projectContentRoot,
                                         bool requiresInitialSave)
    : id_(std::move(id)), source_(std::move(source)), displayName_(std::move(displayName)),
      world_(&world), serializer_(&serializer), commandStack_(&commandStack),
      projectContentRoot_(std::move(projectContentRoot)), commandContext_(world),
      requiresInitialSave_(requiresInitialSave) {}

auto EditorSceneDocument::SourcePath() const noexcept -> std::optional<std::filesystem::path> {
    if (source_.kind == EditorSceneDocumentSourceKind::Unsaved) {
        return std::nullopt;
    }
    return source_.absolutePath;
}

auto EditorSceneDocument::BuildSaveContext() const -> EditorSceneDocumentSaveContext {
    return EditorSceneDocumentSaveContext{
        .sceneWorld = world_,
        .serializer = serializer_,
        .projectContentRoot = projectContentRoot_,
        .projectRoot = projectRoot_,
    };
}

auto EditorSceneDocument::AdmitWrite() const -> Result<void> {
    if (projectAssets_ && projectAssets_->IsOpen()) {
        DUCT_TRY(projectAssets_->ValidateWriteAdmission());
    }
    return Result<void>::Ok();
}

auto EditorSceneDocument::CurrentSaveRevision() const -> Result<std::string> {
    if (world_ == nullptr || serializer_ == nullptr) {
        return Result<std::string>::Err(ErrorCode::InvalidData,
                                        "Scene document save requires sceneWorld and serializer",
                                        duct::ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto bytes, serializer_->Save(*world_));
    return Result<std::string>::Ok(core::FormatSha256Hex(core::Sha256(bytes)));
}

void EditorSceneDocument::MarkSaved() {
    requiresInitialSave_ = false;
    if (commandStack_ != nullptr) {
        commandStack_->MarkSavePoint();
    }
}

void EditorSceneDocument::ApplyCommittedSource(const EditorSceneDocumentSource& source) {
    source_ = source;
    displayName_ = DisplayNameForSource(source_);
}

auto EditorSceneDocument::SourceRevision() const -> Result<std::string> {
    return CurrentSaveRevision();
}

auto EditorSceneDocument::RelocateProjectSource(std::filesystem::path absolutePath,
                                                std::filesystem::path projectRelativePath)
    -> Result<void> {
    if (source_.kind != EditorSceneDocumentSourceKind::ProjectSceneFile) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Only project scene documents can relocate with a folder",
                                 duct::ErrorSubsystem::Editor);
    }
    auto source = EditorSceneDocumentSource::ProjectSceneFile(std::move(absolutePath),
                                                              std::move(projectRelativePath));
    source.sourceAssetId = source_.sourceAssetId;
    DUCT_TRY_ASSIGN(auto id, BuildDocumentIdForSource(source, id_.transientHandle));
    ApplyCommittedSource(source);
    id_ = std::move(id);
    return Result<void>::Ok();
}

auto EditorSceneDocument::CaptureSaveRequest() -> Result<SceneDocumentSaveRequest> {
    return CaptureSceneDocumentSaveRequest(source_, BuildSaveContext());
}

auto EditorSceneDocument::CompleteSaveRequest(SceneDocumentSaveRequest request)
    -> Result<SaveSceneDocumentResult> {
    auto committed = CommitSceneDocumentSaveRequest(request, BuildSaveContext());
    if (committed.IsErr()) {
        return Result<SaveSceneDocumentResult>::Err(std::move(committed).TakeError());
    }
    auto result = std::move(committed).Unwrap();
    if (result.status != SaveSceneDocumentStatus::Saved) {
        return Result<SaveSceneDocumentResult>::Ok(std::move(result));
    }

    auto id = BuildDocumentIdForSource(result.source, id_.transientHandle);
    if (id.IsErr()) {
        return Result<SaveSceneDocumentResult>::Err(std::move(id).TakeError());
    }

    ApplyCommittedSource(result.source);
    id_ = std::move(id).Unwrap();
    result.source = source_;
    DUCT_TRY_ASSIGN(auto currentRevision, CurrentSaveRevision());
    if (currentRevision == result.capturedRevision) {
        MarkSaved();
    }
    if (projectAssets_ && source_.kind == EditorSceneDocumentSourceKind::ProjectSceneFile) {
        projectAssets_->NotifyAuthoredSourceCommitted(result.cleanupDiagnostic);
    }
    return Result<SaveSceneDocumentResult>::Ok(std::move(result));
}

auto EditorSceneDocument::SaveScene() -> Result<SaveSceneDocumentResult> {
    if (source_.kind == EditorSceneDocumentSourceKind::Unsaved) {
        return Result<SaveSceneDocumentResult>::Ok(SaveSceneDocumentResult{
            .status = SaveSceneDocumentStatus::SaveAsRequired,
            .source = source_,
        });
    }
    DUCT_TRY(AdmitWrite());
    DUCT_TRY_ASSIGN(auto request, CaptureSaveRequest());
    return CompleteSaveRequest(std::move(request));
}

auto EditorSceneDocument::Save() -> Result<void> {
    auto saved = SaveScene();
    if (saved.IsErr()) {
        return Result<void>::Err(std::move(saved).TakeError());
    }
    const auto status = saved.Unwrap().status;
    if (status == SaveSceneDocumentStatus::SaveAsRequired) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorSceneDocument::Save: SaveAs required",
                                 duct::ErrorSubsystem::Editor);
    }
    if (status == SaveSceneDocumentStatus::Accepted || status == SaveSceneDocumentStatus::Saving) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorSceneDocument::Save: scene save is not committed",
                                 duct::ErrorSubsystem::Editor);
    }
    if (status != SaveSceneDocumentStatus::Saved) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorSceneDocument::Save: unexpected save status",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto EditorSceneDocument::SaveAs(const std::optional<std::filesystem::path>& selectedPath)
    -> Result<SaveSceneDocumentResult> {
    if (selectedPath && projectAssets_ && projectAssets_->IsOpen()) {
        DUCT_TRY(AdmitWrite());
    }
    if (!selectedPath.has_value()) {
        return Result<SaveSceneDocumentResult>::Ok(SaveSceneDocumentResult{
            .status = SaveSceneDocumentStatus::Cancelled,
            .source = source_,
        });
    }
    DUCT_TRY_ASSIGN(auto classified,
                    ClassifySceneDocumentPath(*selectedPath, projectContentRoot_));
    if (classified.absolutePath == source_.absolutePath) {
        classified.sourceAssetId = source_.sourceAssetId;
    }
    DUCT_TRY_ASSIGN(auto request, CaptureSceneDocumentSaveRequest(classified, BuildSaveContext()));
    return CompleteSaveRequest(std::move(request));
}

auto EditorSceneDocument::IsDirty() const noexcept -> bool {
    return requiresInitialSave_ || (commandStack_ != nullptr && commandStack_->IsDirty());
}

} // namespace duct::editor
