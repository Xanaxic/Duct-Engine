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

struct EditorSceneDocumentController::ActiveSceneDocument {
    editor_framework::EditorDocumentInstanceId handle{};
    EditorSceneDocument* document = nullptr;
};

EditorSceneDocumentController::EditorSceneDocumentController(EditorSceneDocumentControllerDesc desc)
    : desc_(desc) {}

auto EditorSceneDocumentController::Validate() const -> Result<void> {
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
        return Result<void>::Err(ErrorCode::InvalidData,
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

auto EditorSceneDocumentController::ProjectContentRoot() const
    -> std::optional<std::filesystem::path> {
    if (desc_.projectSession != nullptr && desc_.projectSession->HasProject()) {
        return desc_.projectSession->project->contentRoot;
    }
    return std::nullopt;
}

auto EditorSceneDocumentController::GetActiveSceneDocument() const -> Result<ActiveSceneDocument> {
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
    auto* sceneDocument = dynamic_cast<EditorSceneDocument*>(document.Unwrap());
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

auto EditorSceneDocumentController::EnsureDocumentIdAvailableForActive(
    const editor_framework::EditorDocumentId& id) const -> Result<void> {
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

void EditorSceneDocumentController::UpdateBindingFromSource(const EditorSceneDocumentSource& source,
                                                            bool loadedFromDisk,
                                                            bool requiresInitialSave) const {
    if (source.kind == EditorSceneDocumentSourceKind::Unsaved) {
        desc_.binding->scenePath.clear();
        desc_.binding->loadedFromDisk = false;
        desc_.binding->requiresInitialSave = requiresInitialSave;
        return;
    }

    desc_.binding->scenePath = source.absolutePath;
    desc_.binding->loadedFromDisk = loadedFromDisk;
    desc_.binding->requiresInitialSave = requiresInitialSave;
}

auto EditorSceneDocumentController::SaveActiveScene() -> Result<SaveSceneDocumentStatus> {
    auto active = GetActiveSceneDocument();
    if (active.IsErr()) {
        return Result<SaveSceneDocumentStatus>::Err(std::move(active).TakeError());
    }

    auto* document = active.Unwrap().document;
    auto saved = document->SaveScene();
    if (saved.IsErr()) {
        return Result<SaveSceneDocumentStatus>::Err(std::move(saved).TakeError());
    }
    const auto result = std::move(saved).Unwrap();
    if (result.status == SaveSceneDocumentStatus::Saved) {
        UpdateBindingFromSource(document->Source(), true, false);
    }
    return Result<SaveSceneDocumentStatus>::Ok(result.status);
}

auto EditorSceneDocumentController::SaveActiveSceneAs(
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
    auto targetId = EditorSceneDocument::BuildDocumentIdForSource(source.Unwrap(), 0);
    if (targetId.IsErr()) {
        return Result<SaveSceneDocumentStatus>::Err(std::move(targetId).TakeError());
    }
    if (auto available = EnsureDocumentIdAvailableForActive(targetId.Unwrap()); available.IsErr()) {
        return Result<SaveSceneDocumentStatus>::Err(std::move(available).TakeError());
    }

    auto activeValue = active.Unwrap();
    const auto previousId = activeValue.document->Id();
    auto saved = activeValue.document->SaveAs(selectedPath);
    if (saved.IsErr()) {
        return Result<SaveSceneDocumentStatus>::Err(std::move(saved).TakeError());
    }

    const auto result = std::move(saved).Unwrap();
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

    auto refreshed = desc_.documents->RefreshDocumentIdentity(activeValue.handle, previousId);
    if (refreshed.IsErr()) {
        return Result<SaveSceneDocumentStatus>::Err(std::move(refreshed).TakeError());
    }
    UpdateBindingFromSource(activeValue.document->Source(), true, false);
    return Result<SaveSceneDocumentStatus>::Ok(SaveSceneDocumentStatus::Saved);
}

auto EditorSceneDocumentController::OpenScene(
    const std::optional<std::filesystem::path>& selectedPath, OpenSceneDirtyPolicy dirtyPolicy)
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

    auto bytes = ReadBinaryFile(*selectedPath);
    if (bytes.IsErr()) {
        return Result<OpenSceneDocumentResult>::Err(std::move(bytes).TakeError());
    }

    ecs::World loadedWorld;
    scene::SceneWorld loadedSceneWorld{loadedWorld};
    auto loaded = desc_.serializer->Load(loadedSceneWorld, bytes.Unwrap());
    if (loaded.IsErr()) {
        return Result<OpenSceneDocumentResult>::Err(std::move(loaded).TakeError());
    }
    auto loadReport = std::move(loaded).Unwrap();
    auto loadedIndices = loadedSceneWorld.RebuildIndices();
    if (loadedIndices.IsErr()) {
        return Result<OpenSceneDocumentResult>::Err(std::move(loadedIndices).TakeError());
    }

    auto source = ClassifySceneDocumentPath(*selectedPath, ProjectContentRoot());
    if (source.IsErr()) {
        return Result<OpenSceneDocumentResult>::Err(std::move(source).TakeError());
    }
    auto sourceValue = std::move(source).Unwrap();
    auto document =
        EditorSceneDocument::Create(sourceValue, *desc_.sceneWorld, *desc_.serializer,
                                    *desc_.commandStack, ProjectContentRoot(), 0, false,
                                    desc_.projectSession->HasProject()
                                        ? std::optional{desc_.projectSession->project->projectRoot}
                                        : std::nullopt, desc_.projectAssets);
    if (document.IsErr()) {
        return Result<OpenSceneDocumentResult>::Err(std::move(document).TakeError());
    }
    auto documentValue = std::move(document).Unwrap();
    if (auto available = EnsureDocumentIdAvailableForActive(documentValue->Id());
        available.IsErr()) {
        return Result<OpenSceneDocumentResult>::Err(std::move(available).TakeError());
    }
    auto replaceable = desc_.documents->CanReplaceDocument(activeValue.handle, *documentValue);
    if (replaceable.IsErr()) {
        return Result<OpenSceneDocumentResult>::Err(std::move(replaceable).TakeError());
    }

    ecs::World previousWorld = std::move(desc_.sceneWorld->GetWorld());
    desc_.sceneWorld->GetWorld() = std::move(loadedWorld);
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

    *desc_.commandStack = editor_framework::EditorCommandStack{};
    desc_.commandStack->MarkSavePoint();
    DUCT_TRY(desc_.sceneEdit->RequestSelection(EditorSelectionRequest{
        .source = EditorSelectionSource::DocumentLifecycle,
        .target = std::nullopt,
    }));
    UpdateBindingFromSource(sourceValue, true, false);
    return Result<OpenSceneDocumentResult>::Ok(OpenSceneDocumentResult{
        .status = OpenSceneDocumentStatus::Opened,
        .source = std::move(sourceValue),
        .report = std::move(loadReport),
    });
}

auto EditorSceneDocumentController::SyncBindingFromActiveDocument() -> Result<void> {
    auto active = GetActiveSceneDocument();
    if (active.IsErr()) {
        return Result<void>::Err(std::move(active).TakeError());
    }
    UpdateBindingFromSource(active.Unwrap().document->Source(),
                            active.Unwrap().document->SourcePath().has_value(),
                            active.Unwrap().document->IsDirty() &&
                                active.Unwrap().document->Source().kind ==
                                    EditorSceneDocumentSourceKind::Unsaved);
    return Result<void>::Ok();
}

} // namespace duct::editor
