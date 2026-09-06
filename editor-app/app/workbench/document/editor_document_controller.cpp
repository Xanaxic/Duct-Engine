#include "editor_document_controller.h"

#include "editor-app/app/workbench/document/editor_scene_document.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/platform/native_dialog.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_document.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_project_session.h"

#include <cstdint>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

constexpr log::Category kLogCategory{"EditorDocumentController"};

// Load diagnostics must never be dropped: every entry that receives an
// OpenSceneDocumentResult surfaces its report here at least once.
void LogSceneLoadReport(const scene::SceneLoadReport& report) {
    if (!report.HasUnknownComponents()) {
        return;
    }
    for (const auto& unknown : report.unknownComponents) {
        DUCT_LOG_WARN(kLogCategory,
                      "Opened scene has %u unknown component record(s) preserved verbatim: "
                      "typeHash=%llu schemaVersion=%u count=%u",
                      static_cast<unsigned>(unknown.count),
                      static_cast<unsigned long long>(unknown.typeHash), unknown.schemaVersion,
                      unknown.count);
    }
}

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

enum class PendingSaveFollowUp : std::uint8_t {
    Completed,
    Wait,
    SaveAsRequired,
    Cancelled,
    Failed,
};

[[nodiscard]] auto ClassifyPendingSaveStatus(SaveSceneDocumentStatus status)
    -> PendingSaveFollowUp {
    switch (status) {
    case SaveSceneDocumentStatus::Saved:
        return PendingSaveFollowUp::Completed;
    case SaveSceneDocumentStatus::Accepted:
    case SaveSceneDocumentStatus::Saving:
    case SaveSceneDocumentStatus::PendingNativeDialog:
        return PendingSaveFollowUp::Wait;
    case SaveSceneDocumentStatus::SaveAsRequired:
        return PendingSaveFollowUp::SaveAsRequired;
    case SaveSceneDocumentStatus::Cancelled:
        return PendingSaveFollowUp::Cancelled;
    case SaveSceneDocumentStatus::Failed:
        return PendingSaveFollowUp::Failed;
    }
    return PendingSaveFollowUp::Failed;
}

[[nodiscard]] auto IncompleteSaveMessage(SaveSceneDocumentStatus status) -> std::string {
    switch (status) {
    case SaveSceneDocumentStatus::Accepted:
        return "Scene save was accepted and is not committed";
    case SaveSceneDocumentStatus::Saving:
        return "Scene save is still committing";
    case SaveSceneDocumentStatus::Failed:
        return "Scene save failed";
    case SaveSceneDocumentStatus::Saved:
    case SaveSceneDocumentStatus::SaveAsRequired:
    case SaveSceneDocumentStatus::PendingNativeDialog:
    case SaveSceneDocumentStatus::Cancelled:
        return "Scene save did not complete";
    }
    return "Scene save did not complete";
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
                                 "EditorDocumentController: documents are required",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc_.editContext == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorDocumentController: edit context is required",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc_.serializer == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorDocumentController: serializer is required",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc_.binding == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorDocumentController: scene binding is required",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc_.projectSession == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorDocumentController: project session is required",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc_.sceneEdit == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorDocumentController: scene edit coordinator is required",
                                 duct::ErrorSubsystem::Editor);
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

auto EditorDocumentController::SyncBindingFromActiveDocument(scene::SceneWorld* sceneWorldOverride)
    -> Result<void> {
    if (auto valid = Validate(); valid.IsErr()) {
        return valid;
    }
    auto* active = desc_.documents->GetActiveDocument();
    if (active == nullptr || dynamic_cast<EditorSceneDocument*>(active) == nullptr) {
        return Result<void>::Ok();
    }
    return MakeSceneDocumentController(sceneWorldOverride).SyncBindingFromActiveDocument();
}

auto EditorDocumentController::MakeSceneDocumentController(scene::SceneWorld* sceneWorldOverride)
    -> EditorSceneDocumentController {
    auto* editContext = desc_.editContext;
    return EditorSceneDocumentController(EditorSceneDocumentControllerDesc{
        .documents = desc_.documents,
        .sceneWorld = ResolveSceneWorld(sceneWorldOverride),
        .serializer = desc_.serializer,
        .commandStack = editContext != nullptr ? &editContext->commandStack : nullptr,
        .sceneEdit = desc_.sceneEdit,
        .binding = desc_.binding,
        .projectSession = desc_.projectSession,
        .projectAssets = desc_.projectAssets,
    });
}

auto EditorDocumentController::ActiveSceneDocumentForDialog() const
    -> Result<EditorSceneDocument*> {
    if (auto valid = Validate(); valid.IsErr()) {
        return Result<EditorSceneDocument*>::Err(std::move(valid).TakeError());
    }
    auto* activeDoc = desc_.documents->GetActiveDocument();
    if (activeDoc == nullptr) {
        return Result<EditorSceneDocument*>::Err(ErrorCode::InvalidState,
                                                 "EditorDocumentController: no active document",
                                                 duct::ErrorSubsystem::Editor);
    }
    auto* sceneDoc = dynamic_cast<EditorSceneDocument*>(activeDoc);
    if (sceneDoc == nullptr) {
        return Result<EditorSceneDocument*>::Err(
            ErrorCode::InvalidData, "EditorDocumentController: active document is not a scene",
            duct::ErrorSubsystem::Editor);
    }
    return Result<EditorSceneDocument*>::Ok(sceneDoc);
}

auto EditorDocumentController::BuildSaveSceneDialogDesc(platform::Window& ownerWindow)
    -> Result<platform::NativeFileDialogDesc> {
    auto sceneDoc = ActiveSceneDocumentForDialog();
    if (sceneDoc.IsErr()) {
        return Result<platform::NativeFileDialogDesc>::Err(std::move(sceneDoc).TakeError());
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
        return Result<platform::NativeFileDialogDesc>::Err(std::move(sceneDoc).TakeError());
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
    (void)sceneWorldOverride;
    auto begun = BeginSaveSceneAsDialog(ownerWindow, PendingNativeDialogContinuation::None);
    if (begun.IsErr()) {
        return Result<SaveSceneDocumentStatus>::Err(std::move(begun).TakeError());
    }
    return Result<SaveSceneDocumentStatus>::Ok(SaveSceneDocumentStatus::PendingNativeDialog);
}

auto EditorDocumentController::SaveSceneNow(platform::Window* ownerWindow,
                                            scene::SceneWorld* sceneWorldOverride)
    -> Result<SaveSceneDocumentStatus> {
    auto saved = MakeSceneDocumentController(sceneWorldOverride).SaveActiveScene();
    if (saved.IsErr()) {
        return saved;
    }
    if (saved.Unwrap() == SaveSceneDocumentStatus::SaveAsRequired) {
        auto begun = BeginSaveSceneAsDialog(ownerWindow, PendingNativeDialogContinuation::None);
        if (begun.IsErr()) {
            return Result<SaveSceneDocumentStatus>::Err(std::move(begun).TakeError());
        }
        return Result<SaveSceneDocumentStatus>::Ok(SaveSceneDocumentStatus::PendingNativeDialog);
    }
    return saved;
}

auto EditorDocumentController::OpenSceneWithDialog(platform::Window* ownerWindow,
                                                   OpenSceneDirtyPolicy dirtyPolicy,
                                                   scene::SceneWorld* sceneWorldOverride)
    -> Result<OpenSceneDocumentStatus> {
    if (ownerWindow == nullptr) {
        return Result<OpenSceneDocumentStatus>::Err(ErrorCode::InvalidData,
                                                    "Open Scene requires a platform window",
                                                    duct::ErrorSubsystem::Editor);
    }
    (void)sceneWorldOverride;
    auto begun = BeginOpenSceneDialog(ownerWindow, dirtyPolicy);
    if (begun.IsErr()) {
        return Result<OpenSceneDocumentStatus>::Err(std::move(begun).TakeError());
    }
    return Result<OpenSceneDocumentStatus>::Ok(OpenSceneDocumentStatus::PendingNativeDialog);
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
        return Result<void>::Err(std::move(opened).TakeError());
    }
    return Result<void>::Ok();
}

auto EditorDocumentController::BeginSaveSceneAsDialog(platform::Window* ownerWindow,
                                                      PendingNativeDialogContinuation continuation)
    -> Result<void> {
    if (pendingNativeDialog_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState, "A native editor dialog is already open",
                                 duct::ErrorSubsystem::Editor);
    }
    if (ownerWindow == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "Save Scene As requires a platform window",
                                 duct::ErrorSubsystem::Editor);
    }
    auto descResult = BuildSaveSceneDialogDesc(*ownerWindow);
    if (descResult.IsErr()) {
        return Result<void>::Err(std::move(descResult).TakeError());
    }
    auto operation = platform::BeginSaveFileDialog(descResult.Unwrap());
    if (operation.IsErr()) {
        return Result<void>::Err(std::move(operation).TakeError());
    }

    pendingNativeDialog_ = PendingNativeDialogState{
        .kind = PendingNativeDialogKind::SaveSceneAs,
        .operation = operation.Unwrap(),
        .continuation = continuation,
        .requestedAtFrame = frameSerial_,
    };
    return Result<void>::Ok();
}

auto EditorDocumentController::BeginOpenSceneDialog(platform::Window* ownerWindow,
                                                    OpenSceneDirtyPolicy dirtyPolicy)
    -> Result<void> {
    if (pendingNativeDialog_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState, "A native editor dialog is already open",
                                 duct::ErrorSubsystem::Editor);
    }
    if (ownerWindow == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "Open Scene requires a platform window",
                                 duct::ErrorSubsystem::Editor);
    }
    auto descResult = BuildOpenSceneDialogDesc(*ownerWindow);
    if (descResult.IsErr()) {
        return Result<void>::Err(std::move(descResult).TakeError());
    }
    auto operation = platform::BeginOpenFileDialog(descResult.Unwrap());
    if (operation.IsErr()) {
        return Result<void>::Err(std::move(operation).TakeError());
    }

    pendingNativeDialog_ = PendingNativeDialogState{
        .kind = PendingNativeDialogKind::OpenScene,
        .operation = operation.Unwrap(),
        .openPolicy = dirtyPolicy,
        .requestedAtFrame = frameSerial_,
    };
    return Result<void>::Ok();
}

auto EditorDocumentController::HasUnsavedDocument() const noexcept -> bool {
    if (desc_.documents == nullptr) {
        return false;
    }
    for (const auto handle : desc_.documents->DocumentHandles()) {
        auto document = desc_.documents->Get(handle);
        if (document.IsOk() && document.Unwrap() != nullptr && document.Unwrap()->IsDirty()) {
            return true;
        }
    }
    return false;
}

bool EditorDocumentController::HasPendingNativeDialog() const noexcept {
    return pendingNativeDialog_.has_value();
}

auto EditorDocumentController::CanSaveSceneNow() const noexcept -> bool {
    if (desc_.documents == nullptr) {
        return false;
    }
    const auto* activeDoc = desc_.documents->GetActiveDocument();
    return activeDoc != nullptr && activeDoc->IsDirty();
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
                                 std::string(operation) + ": application control is required",
                                 duct::ErrorSubsystem::Editor);
    }
    engine.applicationControl->RequestQuit();
    return Result<void>::Ok();
}

auto EditorDocumentController::RequestClose(EditorCloseRequestSource source)
    -> Result<app::CloseDecision> {
    if (pendingNativeDialog_.has_value()) {
        closeDeferredByNativeDialog_ = source;
        return Result<app::CloseDecision>::Ok(app::CloseDecision::Defer);
    }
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
        return Result<void>::Err(ErrorCode::InvalidState, "No pending editor close request",
                                 duct::ErrorSubsystem::Editor);
    }

    switch (action) {
    case EditorPendingCloseAction::Cancel:
        pendingClose_.reset();
        return Result<void>::Ok();

    case EditorPendingCloseAction::DiscardChanges: {
        auto quit = RequestApplicationQuit(engine, "DiscardChanges close");
        if (quit.IsErr()) {
            RecordPendingCloseError(std::string(quit.GetError().Message()));
            return quit;
        }
        pendingClose_.reset();
        return Result<void>::Ok();
    }

    case EditorPendingCloseAction::SaveAndClose: {
        auto saved = MakeSceneDocumentController(engine.sceneWorld).SaveActiveScene();
        if (saved.IsErr()) {
            const std::string message =
                "Save before close failed: " + std::string(saved.GetError().Message());
            RecordPendingCloseError(message);
            return Result<void>::Err(std::move(saved).TakeError().Code(), message,
                                     duct::ErrorSubsystem::Editor);
        }
        switch (ClassifyPendingSaveStatus(saved.Unwrap())) {
        case PendingSaveFollowUp::Cancelled:
            RecordPendingCloseError({});
            return Result<void>::Ok();
        case PendingSaveFollowUp::SaveAsRequired: {
            auto begun = BeginSaveSceneAsDialog(engine.window,
                                                PendingNativeDialogContinuation::CloseAfterSave);
            if (begun.IsErr()) {
                const std::string message =
                    "Save before close failed: " + std::string(begun.GetError().Message());
                RecordPendingCloseError(message);
                return Result<void>::Err(std::move(begun).TakeError().Code(), message,
                                         duct::ErrorSubsystem::Editor);
            }
            return Result<void>::Ok();
        }
        case PendingSaveFollowUp::Wait:
            return Result<void>::Ok();
        case PendingSaveFollowUp::Failed: {
            const std::string message =
                "Save before close failed: " + IncompleteSaveMessage(saved.Unwrap());
            RecordPendingCloseError(message);
            return Result<void>::Err(ErrorCode::InvalidState, message, duct::ErrorSubsystem::Editor);
        }
        case PendingSaveFollowUp::Completed:
            break;
        }
        auto quit = RequestApplicationQuit(engine, "SaveAndClose close");
        if (quit.IsErr()) {
            RecordPendingCloseError(std::string(quit.GetError().Message()));
            return quit;
        }
        pendingClose_.reset();
        return Result<void>::Ok();
    }
    }

    return Result<void>::Err(ErrorCode::InvalidData, "Unknown pending close action",
                             duct::ErrorSubsystem::Editor);
}

auto EditorDocumentController::CompletePendingDocumentAction(platform::Window* ownerWindow,
                                                             EditorDirtyDecisionAction action)
    -> Result<void> {
    if (!pendingDocumentAction_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState, "No pending editor document action",
                                 duct::ErrorSubsystem::Editor);
    }

    switch (action) {
    case EditorDirtyDecisionAction::Cancel:
        pendingDocumentAction_.reset();
        return Result<void>::Ok();

    case EditorDirtyDecisionAction::DiscardChanges: {
        auto begun = BeginOpenSceneDialog(ownerWindow, OpenSceneDirtyPolicy::ReplaceDirty);
        if (begun.IsErr()) {
            RecordPendingDocumentActionError(std::string(begun.GetError().Message()));
            return Result<void>::Err(std::move(begun).TakeError());
        }
        return Result<void>::Ok();
    }

    case EditorDirtyDecisionAction::SaveAndContinue: {
        auto saved = MakeSceneDocumentController().SaveActiveScene();
        if (saved.IsErr()) {
            const std::string message =
                "Save before opening scene failed: " + std::string(saved.GetError().Message());
            RecordPendingDocumentActionError(message);
            return Result<void>::Err(std::move(saved).TakeError().Code(), message,
                                     duct::ErrorSubsystem::Editor);
        }
        switch (ClassifyPendingSaveStatus(saved.Unwrap())) {
        case PendingSaveFollowUp::Cancelled:
            RecordPendingDocumentActionError({});
            return Result<void>::Ok();
        case PendingSaveFollowUp::SaveAsRequired: {
            auto begun = BeginSaveSceneAsDialog(
                ownerWindow, PendingNativeDialogContinuation::OpenSceneAfterSave);
            if (begun.IsErr()) {
                const std::string message =
                    "Save before opening scene failed: " + std::string(begun.GetError().Message());
                RecordPendingDocumentActionError(message);
                return Result<void>::Err(std::move(begun).TakeError().Code(), message,
                                         duct::ErrorSubsystem::Editor);
            }
            return Result<void>::Ok();
        }
        case PendingSaveFollowUp::Wait:
            return Result<void>::Ok();
        case PendingSaveFollowUp::Failed: {
            const std::string message =
                "Save before opening scene failed: " + IncompleteSaveMessage(saved.Unwrap());
            RecordPendingDocumentActionError(message);
            return Result<void>::Err(ErrorCode::InvalidState, message, duct::ErrorSubsystem::Editor);
        }
        case PendingSaveFollowUp::Completed:
            break;
        }

        auto begun = BeginOpenSceneDialog(ownerWindow, OpenSceneDirtyPolicy::RequireClean);
        if (begun.IsErr()) {
            RecordPendingDocumentActionError(std::string(begun.GetError().Message()));
            return Result<void>::Err(std::move(begun).TakeError());
        }
        return Result<void>::Ok();
    }
    }

    return Result<void>::Err(ErrorCode::InvalidData, "Unknown pending document action",
                             duct::ErrorSubsystem::Editor);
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

auto EditorDocumentController::AdvancePendingNativeDialog(app::EngineContext& engine)
    -> Result<void> {
    if (!pendingNativeDialog_.has_value()) {
        return Result<void>::Ok();
    }

    auto processDeferredClose = [this, &engine]() -> Result<void> {
        if (!closeDeferredByNativeDialog_.has_value()) {
            return Result<void>::Ok();
        }

        const auto source = *closeDeferredByNativeDialog_;
        closeDeferredByNativeDialog_.reset();
        if (HasUnsavedDocument()) {
            pendingClose_ = EditorPendingCloseState{
                .source = source,
                .requestedAtFrame = frameSerial_,
            };
            return Result<void>::Ok();
        }
        return RequestApplicationQuit(engine, "deferred close after native dialog");
    };

    auto polled = pendingNativeDialog_->operation.Poll();
    if (polled.IsErr()) {
        const std::string message = std::string(polled.GetError().Message());
        if (pendingClose_.has_value()) {
            RecordPendingCloseError(message);
        } else if (pendingDocumentAction_.has_value()) {
            RecordPendingDocumentActionError(message);
        } else {
            pendingNativeDialog_.reset();
            return Result<void>::Err(std::move(polled).TakeError().Code(), message,
                                     duct::ErrorSubsystem::Editor);
        }
        pendingNativeDialog_.reset();
        return Result<void>::Ok();
    }

    const auto pollValue = polled.Unwrap();
    if (pollValue.status == platform::NativeDialogOperationStatus::Pending) {
        return Result<void>::Ok();
    }

    const auto state = *pendingNativeDialog_;
    pendingNativeDialog_.reset();

    if (state.kind == PendingNativeDialogKind::SaveSceneAs) {
        auto saved =
            MakeSceneDocumentController(engine.sceneWorld).SaveActiveSceneAs(pollValue.path);
        if (saved.IsErr()) {
            const std::string message = std::string(saved.GetError().Message());
            if (pendingClose_.has_value()) {
                RecordPendingCloseError(message);
            } else if (pendingDocumentAction_.has_value()) {
                RecordPendingDocumentActionError(message);
            } else {
                return Result<void>::Err(std::move(saved).TakeError().Code(), message,
                                         duct::ErrorSubsystem::Editor);
            }
            return Result<void>::Ok();
        }

        if (saved.Unwrap() == SaveSceneDocumentStatus::Cancelled) {
            if (pendingClose_.has_value()) {
                RecordPendingCloseError({});
            } else if (pendingDocumentAction_.has_value()) {
                RecordPendingDocumentActionError({});
            }
            return processDeferredClose();
        }

        const auto followUp = ClassifyPendingSaveStatus(saved.Unwrap());
        if (followUp == PendingSaveFollowUp::Wait) {
            return Result<void>::Ok();
        }
        if (followUp != PendingSaveFollowUp::Completed) {
            const std::string message = IncompleteSaveMessage(saved.Unwrap());
            if (pendingClose_.has_value()) {
                RecordPendingCloseError(message);
            } else if (pendingDocumentAction_.has_value()) {
                RecordPendingDocumentActionError(message);
            } else {
                return Result<void>::Err(ErrorCode::InvalidState, message,
                                         duct::ErrorSubsystem::Editor);
            }
            return Result<void>::Ok();
        }

        if (state.continuation == PendingNativeDialogContinuation::CloseAfterSave) {
            auto quit = RequestApplicationQuit(engine, "SaveAs continuation close");
            if (quit.IsErr()) {
                RecordPendingCloseError(std::string(quit.GetError().Message()));
                return quit;
            }
            pendingClose_.reset();
        } else if (state.continuation == PendingNativeDialogContinuation::OpenSceneAfterSave) {
            auto begun = BeginOpenSceneDialog(engine.window, OpenSceneDirtyPolicy::RequireClean);
            if (begun.IsErr()) {
                RecordPendingDocumentActionError(std::string(begun.GetError().Message()));
                return Result<void>::Err(std::move(begun).TakeError());
            }
            return Result<void>::Ok();
        }
    } else {
        auto opened = MakeSceneDocumentController(engine.sceneWorld)
                          .OpenScene(pollValue.path, state.openPolicy);
        if (opened.IsErr()) {
            const std::string message = std::string(opened.GetError().Message());
            if (pendingDocumentAction_.has_value()) {
                RecordPendingDocumentActionError(message);
                return Result<void>::Ok();
            }
            return Result<void>::Err(std::move(opened).TakeError().Code(), message,
                                     duct::ErrorSubsystem::Editor);
        }
        LogSceneLoadReport(opened.Unwrap().report);
        pendingDocumentAction_.reset();
    }
    return processDeferredClose();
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
