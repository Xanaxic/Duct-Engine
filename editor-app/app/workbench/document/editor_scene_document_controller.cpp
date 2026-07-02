#include "editor_scene_document_controller.h"

#include "editor_scene_document.h"
#include "editor_scene_file_io.h"

#include "engine/core/error/error_code.h"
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
                                 "EditorSceneDocumentController: documents are required");
    }
    if (desc_.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorSceneDocumentController: sceneWorld is required");
    }
    if (desc_.serializer == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorSceneDocumentController: serializer is required");
    }
    if (desc_.commandStack == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorSceneDocumentController: commandStack is required");
    }
    if (desc_.selection == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorSceneDocumentController: selection is required");
    }
    if (desc_.binding == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorSceneDocumentController: binding is required");
    }
    if (desc_.projectSession == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorSceneDocumentController: projectSession is required");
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
        return Result<ActiveSceneDocument>::Err(valid.GetError(), std::string(valid.GetMessage()));
    }

    auto handle = desc_.documents->ActiveDocument();
    if (!handle.IsValid()) {
        return Result<ActiveSceneDocument>::Err(
            ErrorCode::InvalidData, "EditorSceneDocumentController: no active document");
    }
    auto document = desc_.documents->Get(handle);
    if (document.IsErr()) {
        return Result<ActiveSceneDocument>::Err(document.GetError(),
                                                std::string(document.GetMessage()));
    }
    auto* sceneDocument = dynamic_cast<EditorSceneDocument*>(document.Unwrap());
    if (sceneDocument == nullptr) {
        return Result<ActiveSceneDocument>::Err(
            ErrorCode::InvalidData,
            "EditorSceneDocumentController: active document is not a scene");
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
            ErrorCode::InvalidData,
            "EditorSceneDocumentController: target scene document is already open");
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
        return Result<SaveSceneDocumentStatus>::Err(active.GetError(),
                                                    std::string(active.GetMessage()));
    }

    auto* document = active.Unwrap().document;
    if (document->Source().kind == EditorSceneDocumentSourceKind::Unsaved) {
        return Result<SaveSceneDocumentStatus>::Ok(SaveSceneDocumentStatus::SaveAsRequired);
    }

    auto saved = document->Save();
    if (saved.IsErr()) {
        return Result<SaveSceneDocumentStatus>::Err(saved.GetError(),
                                                    std::string(saved.GetMessage()));
    }

    UpdateBindingFromSource(document->Source(), true, false);
    return Result<SaveSceneDocumentStatus>::Ok(SaveSceneDocumentStatus::Saved);
}

auto EditorSceneDocumentController::SaveActiveSceneAs(
    const std::optional<std::filesystem::path>& selectedPath) -> Result<SaveSceneDocumentStatus> {
    auto active = GetActiveSceneDocument();
    if (active.IsErr()) {
        return Result<SaveSceneDocumentStatus>::Err(active.GetError(),
                                                    std::string(active.GetMessage()));
    }
    if (!selectedPath.has_value()) {
        return Result<SaveSceneDocumentStatus>::Ok(SaveSceneDocumentStatus::Cancelled);
    }

    auto source = ClassifySceneDocumentPath(*selectedPath, ProjectContentRoot());
    if (source.IsErr()) {
        return Result<SaveSceneDocumentStatus>::Err(source.GetError(),
                                                    std::string(source.GetMessage()));
    }
    auto targetId = EditorSceneDocument::BuildDocumentIdForSource(source.Unwrap(), 0);
    if (targetId.IsErr()) {
        return Result<SaveSceneDocumentStatus>::Err(targetId.GetError(),
                                                    std::string(targetId.GetMessage()));
    }
    if (auto available = EnsureDocumentIdAvailableForActive(targetId.Unwrap()); available.IsErr()) {
        return Result<SaveSceneDocumentStatus>::Err(available.GetError(),
                                                    std::string(available.GetMessage()));
    }

    auto activeValue = active.Unwrap();
    const auto previousId = activeValue.document->Id();
    auto saved = activeValue.document->SaveAs(selectedPath);
    if (saved.IsErr()) {
        return Result<SaveSceneDocumentStatus>::Err(saved.GetError(),
                                                    std::string(saved.GetMessage()));
    }

    const auto result = std::move(saved).Unwrap();
    if (result.status == SaveSceneDocumentStatus::Cancelled) {
        return Result<SaveSceneDocumentStatus>::Ok(SaveSceneDocumentStatus::Cancelled);
    }
    if (result.status != SaveSceneDocumentStatus::Saved) {
        return Result<SaveSceneDocumentStatus>::Err(
            ErrorCode::InvalidData,
            "EditorSceneDocumentController::SaveActiveSceneAs: unexpected save status");
    }

    auto refreshed = desc_.documents->RefreshDocumentIdentity(activeValue.handle, previousId);
    if (refreshed.IsErr()) {
        return Result<SaveSceneDocumentStatus>::Err(refreshed.GetError(),
                                                    std::string(refreshed.GetMessage()));
    }

    UpdateBindingFromSource(activeValue.document->Source(), true, false);
    return Result<SaveSceneDocumentStatus>::Ok(SaveSceneDocumentStatus::Saved);
}

auto EditorSceneDocumentController::OpenScene(
    const std::optional<std::filesystem::path>& selectedPath, OpenSceneDirtyPolicy dirtyPolicy)
    -> Result<OpenSceneDocumentResult> {
    auto active = GetActiveSceneDocument();
    if (active.IsErr()) {
        return Result<OpenSceneDocumentResult>::Err(active.GetError(),
                                                    std::string(active.GetMessage()));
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
            "EditorSceneDocumentController::OpenScene requires the active scene to be clean");
    }

    auto bytes = ReadBinaryFile(*selectedPath);
    if (bytes.IsErr()) {
        return Result<OpenSceneDocumentResult>::Err(bytes.GetError(),
                                                    std::string(bytes.GetMessage()));
    }

    ecs::World loadedWorld;
    scene::SceneWorld loadedSceneWorld{loadedWorld};
    auto loaded = desc_.serializer->Load(loadedSceneWorld, bytes.Unwrap());
    if (loaded.IsErr()) {
        return Result<OpenSceneDocumentResult>::Err(loaded.GetError(),
                                                    std::string(loaded.GetMessage()));
    }
    auto loadedIndices = loadedSceneWorld.RebuildIndices();
    if (loadedIndices.IsErr()) {
        return Result<OpenSceneDocumentResult>::Err(loadedIndices.GetError(),
                                                    std::string(loadedIndices.GetMessage()));
    }

    auto source = ClassifySceneDocumentPath(*selectedPath, ProjectContentRoot());
    if (source.IsErr()) {
        return Result<OpenSceneDocumentResult>::Err(source.GetError(),
                                                    std::string(source.GetMessage()));
    }
    auto sourceValue = std::move(source).Unwrap();
    auto document =
        EditorSceneDocument::Create(sourceValue, *desc_.sceneWorld, *desc_.serializer,
                                    *desc_.commandStack, ProjectContentRoot(), 0, false);
    if (document.IsErr()) {
        return Result<OpenSceneDocumentResult>::Err(document.GetError(),
                                                    std::string(document.GetMessage()));
    }
    auto documentValue = std::move(document).Unwrap();
    if (auto available = EnsureDocumentIdAvailableForActive(documentValue->Id());
        available.IsErr()) {
        return Result<OpenSceneDocumentResult>::Err(available.GetError(),
                                                    std::string(available.GetMessage()));
    }
    auto replaceable = desc_.documents->CanReplaceDocument(activeValue.handle, *documentValue);
    if (replaceable.IsErr()) {
        return Result<OpenSceneDocumentResult>::Err(replaceable.GetError(),
                                                    std::string(replaceable.GetMessage()));
    }

    ecs::World previousWorld = std::move(desc_.sceneWorld->GetWorld());
    desc_.sceneWorld->GetWorld() = std::move(loadedWorld);
    auto rebuilt = desc_.sceneWorld->RebuildIndices();
    if (rebuilt.IsErr()) {
        desc_.sceneWorld->GetWorld() = std::move(previousWorld);
        (void)desc_.sceneWorld->RebuildIndices();
        return Result<OpenSceneDocumentResult>::Err(rebuilt.GetError(),
                                                    std::string(rebuilt.GetMessage()));
    }

    auto replaced = desc_.documents->ReplaceDocument(activeValue.handle, std::move(documentValue));
    if (replaced.IsErr()) {
        desc_.sceneWorld->GetWorld() = std::move(previousWorld);
        (void)desc_.sceneWorld->RebuildIndices();
        return Result<OpenSceneDocumentResult>::Err(replaced.GetError(),
                                                    std::string(replaced.GetMessage()));
    }

    *desc_.commandStack = editor_framework::EditorCommandStack{};
    desc_.commandStack->MarkSavePoint();
    desc_.selection->Clear();
    UpdateBindingFromSource(sourceValue, true, false);
    return Result<OpenSceneDocumentResult>::Ok(OpenSceneDocumentResult{
        .status = OpenSceneDocumentStatus::Opened,
        .source = std::move(sourceValue),
    });
}

} // namespace duct::editor
