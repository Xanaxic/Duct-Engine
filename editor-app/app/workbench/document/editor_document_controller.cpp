#include "editor_document_controller.h"

#include "editor-app/app/workbench/document/editor_scene_document.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error_code.h"
#include "engine/platform/native_dialog.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_document.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_project_session.h"

#include <string>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto SceneFileFilter() -> platform::NativeDialogFilter {
    return platform::NativeDialogFilter{
        .name = "Duct Scene",
        .pattern = "ductscene",
    };
}

[[nodiscard]] auto ProjectSceneDirectory(const EditorProjectSession& projectSession)
    -> std::filesystem::path {
    if (!projectSession.HasProject()) {
        return {};
    }

    const auto& project = *projectSession.project;
    const auto sceneParent = project.defaultScene.parent_path();
    if (sceneParent.empty()) {
        return project.contentRoot;
    }
    return project.contentRoot / sceneParent;
}

[[nodiscard]] auto SceneDialogInitialDirectory(const EditorSceneDocument& document,
                                               const EditorProjectSession& projectSession)
    -> std::filesystem::path {
    const auto sourcePath = document.SourcePath();
    if (sourcePath.has_value() && !sourcePath->empty()) {
        return sourcePath->parent_path();
    }
    return ProjectSceneDirectory(projectSession);
}

[[nodiscard]] auto SceneDialogDefaultFileName(const EditorSceneDocument& document) -> std::string {
    const auto sourcePath = document.SourcePath();
    if (sourcePath.has_value() && !sourcePath->filename().empty()) {
        return sourcePath->filename().string();
    }
    const auto displayName = document.DisplayName();
    if (!displayName.empty()) {
        return std::string(displayName);
    }
    return "Untitled.ductscene";
}

} // namespace

auto EditorDocumentController::Initialize(EditorDocumentControllerDesc desc) -> Result<void> {
    desc_ = desc;
    return Validate();
}

void EditorDocumentController::SetFrameSerial(std::uint64_t frameSerial) noexcept {
    frameSerial_ = frameSerial;
}

auto EditorDocumentController::Validate() const -> Result<void> {
    if (desc_.documents == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorDocumentController: documents are required");
    }
    if (desc_.editContext == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorDocumentController: edit context is required");
    }
    if (desc_.serializer == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorDocumentController: serializer is required");
    }
    if (desc_.binding == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorDocumentController: scene binding is required");
    }
    if (desc_.projectSession == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorDocumentController: project session is required");
    }
    return Result<void>::Ok();
}

auto EditorDocumentController::ResolveSceneWorld(scene::SceneWorld* sceneWorldOverride) const
    -> scene::SceneWorld* {
    if (sceneWorldOverride != nullptr) {
        return sceneWorldOverride;
    }
    if (desc_.editContext == nullptr) {
        return nullptr;
    }
    return desc_.editContext->sceneWorld;
}

auto EditorDocumentController::MakeSceneDocumentController(scene::SceneWorld* sceneWorldOverride)
    -> EditorSceneDocumentController {
    auto* editContext = desc_.editContext;
    return EditorSceneDocumentController(EditorSceneDocumentControllerDesc{
        .documents = desc_.documents,
        .sceneWorld = ResolveSceneWorld(sceneWorldOverride),
        .serializer = desc_.serializer,
        .commandStack = editContext != nullptr ? &editContext->commandStack : nullptr,
        .selection = editContext != nullptr ? &editContext->selection : nullptr,
        .binding = desc_.binding,
        .projectSession = desc_.projectSession,
    });
}

auto EditorDocumentController::ActiveSceneDocumentForDialog() const -> Result<EditorSceneDocument*> {
    if (auto valid = Validate(); valid.IsErr()) {
        return Result<EditorSceneDocument*>::Err(valid.GetError(), std::string(valid.GetMessage()));
    }
    auto* activeDoc = desc_.documents->GetActiveDocument();
    if (activeDoc == nullptr) {
        return Result<EditorSceneDocument*>::Err(ErrorCode::InvalidData,
                                                 "EditorDocumentController: no active document");
    }
    auto* sceneDoc = dynamic_cast<EditorSceneDocument*>(activeDoc);
    if (sceneDoc == nullptr) {
        return Result<EditorSceneDocument*>::Err(
            ErrorCode::InvalidData, "EditorDocumentController: active document is not a scene");
    }
    return Result<EditorSceneDocument*>::Ok(sceneDoc);
}

auto EditorDocumentController::BuildSaveSceneDialogDesc(platform::Window& ownerWindow)
    -> Result<platform::NativeFileDialogDesc> {
    auto sceneDoc = ActiveSceneDocumentForDialog();
    if (sceneDoc.IsErr()) {
        return Result<platform::NativeFileDialogDesc>::Err(sceneDoc.GetError(),
                                                           std::string(sceneDoc.GetMessage()));
    }

    platform::NativeFileDialogDesc dialogDesc;
    dialogDesc.owner = &ownerWindow;
    dialogDesc.title = "Save Scene As";
    dialogDesc.filters.push_back(SceneFileFilter());
    dialogDesc.initialDirectory =
        SceneDialogInitialDirectory(*sceneDoc.Unwrap(), *desc_.projectSession);
    dialogDesc.defaultFileName = SceneDialogDefaultFileName(*sceneDoc.Unwrap());
    return Result<platform::NativeFileDialogDesc>::Ok(std::move(dialogDesc));
}

auto EditorDocumentController::BuildOpenSceneDialogDesc(platform::Window& ownerWindow)
    -> Result<platform::NativeFileDialogDesc> {
    auto sceneDoc = ActiveSceneDocumentForDialog();
    if (sceneDoc.IsErr()) {
        return Result<platform::NativeFileDialogDesc>::Err(sceneDoc.GetError(),
                                                           std::string(sceneDoc.GetMessage()));
    }

    platform::NativeFileDialogDesc dialogDesc;
    dialogDesc.owner = &ownerWindow;
    dialogDesc.title = "Open Scene";
    dialogDesc.filters.push_back(SceneFileFilter());
    dialogDesc.initialDirectory =
        SceneDialogInitialDirectory(*sceneDoc.Unwrap(), *desc_.projectSession);
    return Result<platform::NativeFileDialogDesc>::Ok(std::move(dialogDesc));
}

auto EditorDocumentController::SaveSceneAsWithDialog(platform::Window* ownerWindow,
                                                     scene::SceneWorld* sceneWorldOverride)
    -> Result<SaveSceneDocumentStatus> {
    if (ownerWindow == nullptr) {
        return Result<SaveSceneDocumentStatus>::Err(ErrorCode::InvalidData,
                                                    "Save Scene As requires a platform window");
    }
    auto descResult = BuildSaveSceneDialogDesc(*ownerWindow);
    if (descResult.IsErr()) {
        return Result<SaveSceneDocumentStatus>::Err(descResult.GetError(),
                                                    std::string(descResult.GetMessage()));
    }
    auto selectedPath = platform::SaveFileDialog(descResult.Unwrap());
    if (selectedPath.IsErr()) {
        return Result<SaveSceneDocumentStatus>::Err(selectedPath.GetError(),
                                                    std::string(selectedPath.GetMessage()));
    }
    return MakeSceneDocumentController(sceneWorldOverride).SaveActiveSceneAs(selectedPath.Unwrap());
}

auto EditorDocumentController::SaveSceneNow(platform::Window* ownerWindow,
                                            scene::SceneWorld* sceneWorldOverride)
    -> Result<SaveSceneDocumentStatus> {
    auto saved = MakeSceneDocumentController(sceneWorldOverride).SaveActiveScene();
    if (saved.IsErr()) {
        return saved;
    }
    if (saved.Unwrap() == SaveSceneDocumentStatus::SaveAsRequired) {
        return SaveSceneAsWithDialog(ownerWindow, sceneWorldOverride);
    }
    return saved;
}

auto EditorDocumentController::OpenSceneWithDialog(platform::Window* ownerWindow,
                                                   OpenSceneDirtyPolicy dirtyPolicy,
                                                   scene::SceneWorld* sceneWorldOverride)
    -> Result<OpenSceneDocumentStatus> {
    if (ownerWindow == nullptr) {
        return Result<OpenSceneDocumentStatus>::Err(ErrorCode::InvalidData,
                                                    "Open Scene requires a platform window");
    }
    auto descResult = BuildOpenSceneDialogDesc(*ownerWindow);
    if (descResult.IsErr()) {
        return Result<OpenSceneDocumentStatus>::Err(descResult.GetError(),
                                                    std::string(descResult.GetMessage()));
    }
    auto selectedPath = platform::OpenFileDialog(descResult.Unwrap());
    if (selectedPath.IsErr()) {
        return Result<OpenSceneDocumentStatus>::Err(selectedPath.GetError(),
                                                    std::string(selectedPath.GetMessage()));
    }
    auto opened =
        MakeSceneDocumentController(sceneWorldOverride).OpenScene(selectedPath.Unwrap(), dirtyPolicy);
    if (opened.IsErr()) {
        return Result<OpenSceneDocumentStatus>::Err(opened.GetError(),
                                                    std::string(opened.GetMessage()));
    }
    return Result<OpenSceneDocumentStatus>::Ok(opened.Unwrap().status);
}

auto EditorDocumentController::RequestOpenScene(platform::Window* ownerWindow) -> Result<void> {
    if (HasUnsavedDocument()) {
        if (!pendingClose_.has_value() && !pendingDocumentAction_.has_value()) {
            pendingDocumentAction_ = EditorPendingDocumentActionState{
                .kind = EditorPendingDocumentActionKind::OpenScene,
                .requestedAtFrame = frameSerial_,
            };
        }
        return Result<void>::Ok();
    }

    auto opened = OpenSceneWithDialog(ownerWindow, OpenSceneDirtyPolicy::RequireClean);
    if (opened.IsErr()) {
        return Result<void>::Err(opened.GetError(), std::string(opened.GetMessage()));
    }
    return Result<void>::Ok();
}

auto EditorDocumentController::HasUnsavedDocument() const noexcept -> bool {
    if (desc_.documents == nullptr) {
        return false;
    }
    const auto* activeDoc = desc_.documents->GetActiveDocument();
    return activeDoc != nullptr && activeDoc->IsDirty();
}

auto EditorDocumentController::CanSaveSceneNow() const noexcept -> bool {
    return HasUnsavedDocument();
}

void EditorDocumentController::RecordPendingCloseError(std::string message) {
    if (pendingClose_.has_value()) {
        pendingClose_->errorMessage = std::move(message);
    }
}

void EditorDocumentController::RecordPendingDocumentActionError(std::string message) {
    if (pendingDocumentAction_.has_value()) {
        pendingDocumentAction_->errorMessage = std::move(message);
    }
}

auto EditorDocumentController::RequestApplicationQuit(app::EngineContext& engine,
                                                      const char* operation) -> Result<void> {
    if (engine.applicationControl == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(operation) + ": application control is required");
    }
    engine.applicationControl->RequestQuit();
    return Result<void>::Ok();
}

auto EditorDocumentController::RequestClose(EditorCloseRequestSource source)
    -> Result<app::CloseDecision> {
    if (!HasUnsavedDocument()) {
        pendingClose_.reset();
        return Result<app::CloseDecision>::Ok(app::CloseDecision::Proceed);
    }

    if (!pendingClose_.has_value()) {
        pendingDocumentAction_.reset();
        pendingClose_ = EditorPendingCloseState{
            .source = source,
            .requestedAtFrame = frameSerial_,
        };
    }
    return Result<app::CloseDecision>::Ok(app::CloseDecision::Defer);
}

auto EditorDocumentController::CompletePendingClose(app::EngineContext& engine,
                                                    EditorPendingCloseAction action)
    -> Result<void> {
    if (!pendingClose_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData, "No pending editor close request");
    }

    switch (action) {
    case EditorPendingCloseAction::Cancel:
        pendingClose_.reset();
        return Result<void>::Ok();

    case EditorPendingCloseAction::DiscardChanges: {
        auto quit = RequestApplicationQuit(engine, "DiscardChanges close");
        if (quit.IsErr()) {
            RecordPendingCloseError(std::string(quit.GetMessage()));
            return quit;
        }
        pendingClose_.reset();
        return Result<void>::Ok();
    }

    case EditorPendingCloseAction::SaveAndClose: {
        auto saved = SaveSceneNow(engine.window, engine.sceneWorld);
        if (saved.IsErr()) {
            const std::string message =
                "Save before close failed: " + std::string(saved.GetMessage());
            RecordPendingCloseError(message);
            return Result<void>::Err(saved.GetError(), message);
        }
        if (saved.Unwrap() == SaveSceneDocumentStatus::Cancelled) {
            RecordPendingCloseError({});
            return Result<void>::Ok();
        }
        auto quit = RequestApplicationQuit(engine, "SaveAndClose close");
        if (quit.IsErr()) {
            RecordPendingCloseError(std::string(quit.GetMessage()));
            return quit;
        }
        pendingClose_.reset();
        return Result<void>::Ok();
    }
    }

    return Result<void>::Err(ErrorCode::InvalidData, "Unknown pending close action");
}

auto EditorDocumentController::CompletePendingDocumentAction(platform::Window* ownerWindow,
                                                             EditorDirtyDecisionAction action)
    -> Result<void> {
    if (!pendingDocumentAction_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData, "No pending editor document action");
    }

    switch (action) {
    case EditorDirtyDecisionAction::Cancel:
        pendingDocumentAction_.reset();
        return Result<void>::Ok();

    case EditorDirtyDecisionAction::DiscardChanges: {
        auto opened = OpenSceneWithDialog(ownerWindow, OpenSceneDirtyPolicy::ReplaceDirty);
        if (opened.IsErr()) {
            RecordPendingDocumentActionError(std::string(opened.GetMessage()));
            return Result<void>::Err(opened.GetError(), std::string(opened.GetMessage()));
        }
        pendingDocumentAction_.reset();
        return Result<void>::Ok();
    }

    case EditorDirtyDecisionAction::SaveAndContinue: {
        auto saved = SaveSceneNow(ownerWindow);
        if (saved.IsErr()) {
            const std::string message =
                "Save before opening scene failed: " + std::string(saved.GetMessage());
            RecordPendingDocumentActionError(message);
            return Result<void>::Err(saved.GetError(), message);
        }
        if (saved.Unwrap() == SaveSceneDocumentStatus::Cancelled) {
            RecordPendingDocumentActionError({});
            return Result<void>::Ok();
        }

        auto opened = OpenSceneWithDialog(ownerWindow, OpenSceneDirtyPolicy::RequireClean);
        if (opened.IsErr()) {
            RecordPendingDocumentActionError(std::string(opened.GetMessage()));
            return Result<void>::Err(opened.GetError(), std::string(opened.GetMessage()));
        }
        pendingDocumentAction_.reset();
        return Result<void>::Ok();
    }
    }

    return Result<void>::Err(ErrorCode::InvalidData, "Unknown pending document action");
}

auto EditorDocumentController::CompletePendingDirtyDecision(app::EngineContext& engine,
                                                            EditorDirtyDecisionAction action)
    -> Result<void> {
    if (pendingClose_.has_value()) {
        switch (action) {
        case EditorDirtyDecisionAction::Cancel:
            return CompletePendingClose(engine, EditorPendingCloseAction::Cancel);
        case EditorDirtyDecisionAction::DiscardChanges:
            return CompletePendingClose(engine, EditorPendingCloseAction::DiscardChanges);
        case EditorDirtyDecisionAction::SaveAndContinue:
            return CompletePendingClose(engine, EditorPendingCloseAction::SaveAndClose);
        }
    }
    if (pendingDocumentAction_.has_value()) {
        return CompletePendingDocumentAction(engine.window, action);
    }
    return Result<void>::Ok();
}

auto EditorDocumentController::PendingClose() const noexcept
    -> const std::optional<EditorPendingCloseState>& {
    return pendingClose_;
}

auto EditorDocumentController::PendingDocumentAction() const noexcept
    -> const std::optional<EditorPendingDocumentActionState>& {
    return pendingDocumentAction_;
}

} // namespace duct::editor
