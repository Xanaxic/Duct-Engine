#include "editor_scene_document_controller.h"

#include "editor_scene_document.h"
#include "editor_scene_file_io.h"

#include "editor-app/app/product/editor_project_assets.h"
#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ecs/world.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_document.h"
#include "engine/ui/editor_framework/editor_document_id.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_project_session.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace duct::editor {

struct SceneDocumentController::ActiveSceneDocument {
    editor_framework::DocumentInstanceId handle{};
    SceneDocument* document = nullptr;
};

SceneDocumentController::SceneDocumentController(SceneDocumentControllerDesc desc) : desc_(desc) {}

auto SceneDocumentController::Validate() const -> Result<void> {
    if (desc_.documents == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorSceneDocumentController: documents are required",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc_.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorSceneDocumentController: sceneWorld is required",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc_.serializer == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorSceneDocumentController: serializer is required",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc_.commandStack == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorSceneDocumentController: commandStack is required",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc_.sceneEdit == nullptr) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorSceneDocumentController: scene edit coordinator is required",
            duct::ErrorSubsystem::Editor);
    }
    if (desc_.binding == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorSceneDocumentController: binding is required",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc_.projectSession == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorSceneDocumentController: projectSession is required",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto SceneDocumentController::ProjectContentRoot() const -> std::optional<std::filesystem::path> {
    if (desc_.projectSession != nullptr && desc_.projectSession->HasProject()) {
        return desc_.projectSession->project->contentRoot;
    }
    return std::nullopt;
}

auto SceneDocumentController::GetActiveSceneDocument() const -> Result<ActiveSceneDocument> {
    if (auto valid = Validate(); valid.IsErr()) {
        return Result<ActiveSceneDocument>::Err(std::move(valid).TakeError());
    }

    auto handle = desc_.documents->ActiveDocument();
    if (!handle.IsValid()) {
        return Result<ActiveSceneDocument>::Err(ErrorCode::InvalidState,
                                                "EditorSceneDocumentController: no active document",
                                                duct::ErrorSubsystem::Editor);
    }
    auto document = desc_.documents->Get(handle);
    if (document.IsErr()) {
        return Result<ActiveSceneDocument>::Err(std::move(document).TakeError());
    }
    auto* sceneDocument = dynamic_cast<SceneDocument*>(document.Unwrap());
    if (sceneDocument == nullptr) {
        return Result<ActiveSceneDocument>::Err(
            ErrorCode::InvalidData, "EditorSceneDocumentController: active document is not a scene",
            duct::ErrorSubsystem::Editor);
    }

    return Result<ActiveSceneDocument>::Ok(ActiveSceneDocument{
        .handle = handle,
        .document = sceneDocument,
    });
}

auto SceneDocumentController::EnsureDocumentIdAvailable(
    const editor_framework::DocumentId& id) const -> Result<void> {
    auto active = desc_.documents->ActiveDocument();
    auto existing = desc_.documents->Find(id);
    if (existing.IsOk() && existing.Unwrap() != active) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "EditorSceneDocumentController: target scene document is already open",
            duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

void SceneDocumentController::UpdateBindingFromSource(const SceneDocumentSource& source,
                                                      bool loadedFromDisk,
                                                      bool requiresInitialSave) const {
    if (source.kind == SceneDocumentSourceKind::Unsaved) {
        desc_.binding->scenePath.clear();
        desc_.binding->loadedFromDisk = false;
        desc_.binding->requiresInitialSave = requiresInitialSave;
        return;
    }

    desc_.binding->scenePath = source.absolutePath;
    desc_.binding->loadedFromDisk = loadedFromDisk;
    desc_.binding->requiresInitialSave = requiresInitialSave;
}

auto SceneDocumentController::SaveActiveScene() -> Result<SaveSceneDocumentStatus> {
    auto active = GetActiveSceneDocument();
    if (active.IsErr()) {
        return Result<SaveSceneDocumentStatus>::Err(std::move(active).TakeError());
    }

    auto* document = active.Unwrap().document;
    DUCT_TRY(desc_.sceneEdit->CancelActive(InteractionCancelReason::DocumentSaving));
    DUCT_TRY_ASSIGN(const auto result, document->SaveScene());
    if (result.status == SaveSceneDocumentStatus::Saved) {
        UpdateBindingFromSource(document->Source(), true, false);
    }
    return Result<SaveSceneDocumentStatus>::Ok(result.status);
}

auto SceneDocumentController::SaveActiveSceneAs(
    const std::optional<std::filesystem::path>& selectedPath) -> Result<SaveSceneDocumentStatus> {
    auto active = GetActiveSceneDocument();
    if (active.IsErr()) {
        return Result<SaveSceneDocumentStatus>::Err(std::move(active).TakeError());
    }
    if (!selectedPath.has_value()) {
        return Result<SaveSceneDocumentStatus>::Ok(SaveSceneDocumentStatus::Cancelled);
    }

    auto source = ClassifySceneDocumentPath(*selectedPath, ProjectContentRoot());
    if (source.IsErr()) {
        return Result<SaveSceneDocumentStatus>::Err(std::move(source).TakeError());
    }
    auto targetId = SceneDocument::BuildDocumentIdForSource(source.Unwrap(), 0);
    if (targetId.IsErr()) {
        return Result<SaveSceneDocumentStatus>::Err(std::move(targetId).TakeError());
    }
    if (auto available = EnsureDocumentIdAvailable(targetId.Unwrap()); available.IsErr()) {
        return Result<SaveSceneDocumentStatus>::Err(std::move(available).TakeError());
    }

    auto activeValue = active.Unwrap();
    const auto previousId = activeValue.document->Id();
    DUCT_TRY(desc_.sceneEdit->CancelActive(InteractionCancelReason::DocumentSaving));
    DUCT_TRY_ASSIGN(const auto result, activeValue.document->SaveAs(selectedPath));
    if (result.status == SaveSceneDocumentStatus::Cancelled) {
        return Result<SaveSceneDocumentStatus>::Ok(SaveSceneDocumentStatus::Cancelled);
    }
    if (result.status == SaveSceneDocumentStatus::Accepted ||
        result.status == SaveSceneDocumentStatus::Saving) {
        return Result<SaveSceneDocumentStatus>::Ok(result.status);
    }
    if (result.status != SaveSceneDocumentStatus::Saved) {
        return Result<SaveSceneDocumentStatus>::Err(
            ErrorCode::InvalidData,
            "EditorSceneDocumentController::SaveActiveSceneAs: unexpected save status",
            duct::ErrorSubsystem::Editor);
    }

    DUCT_TRY(desc_.documents->RefreshDocumentIdentity(activeValue.handle, previousId));
    UpdateBindingFromSource(activeValue.document->Source(), true, false);
    return Result<SaveSceneDocumentStatus>::Ok(SaveSceneDocumentStatus::Saved);
}

auto SceneDocumentController::OpenScene(const std::optional<std::filesystem::path>& selectedPath,
                                        OpenSceneDirtyPolicy dirtyPolicy)
    -> Result<OpenSceneDocumentResult> {
    auto active = GetActiveSceneDocument();
    if (active.IsErr()) {
        return Result<OpenSceneDocumentResult>::Err(std::move(active).TakeError());
    }
    if (!selectedPath.has_value()) {
        return Result<OpenSceneDocumentResult>::Ok(OpenSceneDocumentResult{
            .status = OpenSceneDocumentStatus::Cancelled,
        });
    }
    const auto activeValue = active.Unwrap();
    if (dirtyPolicy == OpenSceneDirtyPolicy::RequireClean && activeValue.document->IsDirty()) {
        return Result<OpenSceneDocumentResult>::Err(
            ErrorCode::InvalidData,
            "EditorSceneDocumentController::OpenScene requires the active scene to be clean",
            duct::ErrorSubsystem::Editor);
    }

    auto bytes = ReadBinaryFile(*selectedPath, kMaxSceneFileBytes);
    if (bytes.IsErr()) {
        return Result<OpenSceneDocumentResult>::Err(std::move(bytes).TakeError());
    }

    ecs::World loadedWorld;
    scene::World loadedSceneWorld{loadedWorld};
    DUCT_TRY_ASSIGN(auto loadReport,
                    desc_.serializer->LoadForEditing(loadedSceneWorld, bytes.Unwrap()));

    auto source = ClassifySceneDocumentPath(*selectedPath, ProjectContentRoot());
    if (source.IsErr()) {
        return Result<OpenSceneDocumentResult>::Err(std::move(source).TakeError());
    }
    auto sourceValue = std::move(source).Unwrap();
    auto document = SceneDocument::Create(
        sourceValue, *desc_.sceneWorld, *desc_.serializer, *desc_.commandStack,
        ProjectContentRoot(), 0, loadReport.migratedIrradianceVolumes != 0,
        desc_.projectSession->HasProject()
            ? std::optional{desc_.projectSession->project->projectRoot}
            : std::nullopt,
        desc_.projectAssets);
    if (document.IsErr()) {
        return Result<OpenSceneDocumentResult>::Err(std::move(document).TakeError());
    }
    auto documentValue = std::move(document).Unwrap();
    if (auto available = EnsureDocumentIdAvailable(documentValue->Id()); available.IsErr()) {
        return Result<OpenSceneDocumentResult>::Err(std::move(available).TakeError());
    }
    DUCT_TRY(desc_.documents->CanReplaceDocument(activeValue.handle, *documentValue));
    DUCT_TRY(desc_.sceneEdit->NotifyDocumentChanging());

    ecs::World previousWorld = std::move(desc_.sceneWorld->GetWorld());
    desc_.sceneWorld->GetWorld() = std::move(loadedWorld);
    // Indices built on the temporary wrapper are dropped with it; indices are only
    // rebuilt here, on the world adopted into the active SceneWorld.
    auto rebuilt = desc_.sceneWorld->RebuildIndices();
    if (rebuilt.IsErr()) {
        desc_.sceneWorld->GetWorld() = std::move(previousWorld);
        (void)desc_.sceneWorld->RebuildIndices();
        return Result<OpenSceneDocumentResult>::Err(std::move(rebuilt).TakeError());
    }

    auto replaced = desc_.documents->ReplaceDocument(activeValue.handle, std::move(documentValue));
    if (replaced.IsErr()) {
        desc_.sceneWorld->GetWorld() = std::move(previousWorld);
        (void)desc_.sceneWorld->RebuildIndices();
        return Result<OpenSceneDocumentResult>::Err(std::move(replaced).TakeError());
    }

    // The SceneWorld wrapper survives the ECS replacement; its in-memory lightmap does not.
    DUCT_TRY(desc_.sceneWorld->SetLightmaps(nullptr));
    desc_.sceneWorld->SetBakedLightmapAssetId(loadedSceneWorld.GetBakedLightmapAssetId());
    // Publish the new borrowed document and its generation at the replacement commit, not when
    // the asynchronous Open dialog starts. Cancelled/failed loads keep the prior generation.
    desc_.sceneEdit->SetActiveDocument(desc_.documents->GetActiveDocument());
    *desc_.commandStack = editor_framework::CommandStack{};
    desc_.commandStack->MarkSavePoint();
    DUCT_TRY(desc_.sceneEdit->RequestSelection(SelectionRequest{
        .source = SelectionSource::DocumentLifecycle,
    }));
    UpdateBindingFromSource(sourceValue, true, loadReport.migratedIrradianceVolumes != 0);
    return Result<OpenSceneDocumentResult>::Ok(OpenSceneDocumentResult{
        .status = OpenSceneDocumentStatus::Opened,
        .source = std::move(sourceValue),
        .report = std::move(loadReport),
    });
}

auto SceneDocumentController::SyncBindingFromActiveDocument() -> Result<void> {
    auto active = GetActiveSceneDocument();
    if (active.IsErr()) {
        return Result<void>::Err(std::move(active).TakeError());
    }
    UpdateBindingFromSource(
        active.Unwrap().document->Source(), active.Unwrap().document->SourcePath().has_value(),
        active.Unwrap().document->IsDirty() &&
            active.Unwrap().document->Source().kind == SceneDocumentSourceKind::Unsaved);
    return Result<void>::Ok();
}

} // namespace duct::editor
