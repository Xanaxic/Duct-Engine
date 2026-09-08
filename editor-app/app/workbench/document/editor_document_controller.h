#pragma once

#include "editor-app/app/workbench/document/editor_dirty_document_state.h"
#include "editor-app/app/workbench/document/editor_scene_document_controller.h"

#include "engine/application/render_path.h"
#include "engine/core/error/result.h"
#include "engine/platform/native_dialog.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace duct::app {
struct EngineContext;
} // namespace duct::app

namespace duct::editor_framework {
class DocumentRegistry;
struct EditContext;
} // namespace duct::editor_framework

namespace duct::platform {
class Window;
struct NativeFileDialogDesc;
} // namespace duct::platform

namespace duct::scene {
class SceneSerializer;
class SceneWorld;
} // namespace duct::scene

namespace duct::editor {

struct ProjectSession;
struct SceneBinding;
class ProjectAssets;
class SceneDocument;
class SceneEditCoordinator;

struct DocumentControllerDesc {
    editor_framework::DocumentRegistry* documents = nullptr;
    editor_framework::EditContext* editContext = nullptr;
    const scene::SceneSerializer* serializer = nullptr;
    SceneBinding* binding = nullptr;
    const ProjectSession* projectSession = nullptr;
    SceneEditCoordinator* sceneEdit = nullptr;
    ProjectAssets* projectAssets = nullptr;
};

class DocumentController {
  public:
    [[nodiscard]] auto Initialize(DocumentControllerDesc desc) -> Result<void>;

    void SetFrameSerial(std::uint64_t frameSerial) noexcept;

    [[nodiscard]] auto SaveSceneAsWithDialog(platform::Window* ownerWindow,
                                             scene::SceneWorld* sceneWorldOverride = nullptr)
        -> Result<SaveSceneDocumentStatus>;

    [[nodiscard]] auto SaveSceneNow(platform::Window* ownerWindow,
                                    scene::SceneWorld* sceneWorldOverride = nullptr)
        -> Result<SaveSceneDocumentStatus>;

    [[nodiscard]] auto OpenSceneWithDialog(platform::Window* ownerWindow,
                                           OpenSceneDirtyPolicy dirtyPolicy,
                                           scene::SceneWorld* sceneWorldOverride = nullptr)
        -> Result<OpenSceneDocumentStatus>;

    [[nodiscard]] auto RequestOpenScene(platform::Window* ownerWindow) -> Result<void>;

    [[nodiscard]] auto RequestClose(CloseRequestSource source) -> Result<app::CloseDecision>;

    [[nodiscard]] auto CompletePendingClose(app::EngineContext& engine,
                                            PendingCloseAction action) -> Result<void>;

    [[nodiscard]] auto CompletePendingDirtyDecision(app::EngineContext& engine,
                                                    DirtyDecisionAction action)
        -> Result<void>;
    [[nodiscard]] auto AdvancePendingNativeDialog(app::EngineContext& engine) -> Result<void>;

    [[nodiscard]] auto PendingClose() const noexcept
        -> const std::optional<PendingCloseState>&;

    [[nodiscard]] auto PendingDocumentAction() const noexcept
        -> const std::optional<PendingDocumentActionState>&;

    [[nodiscard]] auto HasPendingNativeDialog() const noexcept -> bool;
    [[nodiscard]] auto HasUnsavedDocument() const noexcept -> bool;
    [[nodiscard]] auto CanSaveSceneNow() const noexcept -> bool;
    [[nodiscard]] auto
    SyncBindingFromActiveDocument(scene::SceneWorld* sceneWorldOverride = nullptr) -> Result<void>;

  private:
    enum class PendingNativeDialogKind : std::uint8_t {
        SaveSceneAs,
        OpenScene,
    };

    enum class PendingNativeDialogContinuation : std::uint8_t {
        None,
        CloseAfterSave,
        OpenSceneAfterSave,
    };

    struct PendingNativeDialogState {
        PendingNativeDialogKind kind = PendingNativeDialogKind::SaveSceneAs;
        platform::NativeDialogOperation operation;
        OpenSceneDirtyPolicy openPolicy = OpenSceneDirtyPolicy::RequireClean;
        PendingNativeDialogContinuation continuation = PendingNativeDialogContinuation::None;
        std::uint64_t requestedAtFrame = 0;
    };

    [[nodiscard]] auto Validate() const -> Result<void>;
    [[nodiscard]] auto ResolveSceneWorld(scene::SceneWorld* sceneWorldOverride) const
        -> scene::SceneWorld*;
    [[nodiscard]] auto MakeSceneDocumentController(scene::SceneWorld* sceneWorldOverride = nullptr)
        -> SceneDocumentController;
    [[nodiscard]] auto ActiveSceneDocumentForDialog() const -> Result<SceneDocument*>;
    [[nodiscard]] auto BuildSaveSceneDialogDesc(platform::Window& ownerWindow)
        -> Result<platform::NativeFileDialogDesc>;
    [[nodiscard]] auto BuildOpenSceneDialogDesc(platform::Window& ownerWindow)
        -> Result<platform::NativeFileDialogDesc>;
    [[nodiscard]] auto BeginSaveSceneAsDialog(platform::Window* ownerWindow,
                                              PendingNativeDialogContinuation continuation)
        -> Result<void>;
    [[nodiscard]] auto BeginOpenSceneDialog(platform::Window* ownerWindow,
                                            OpenSceneDirtyPolicy dirtyPolicy) -> Result<void>;
    [[nodiscard]] auto CompletePendingDocumentAction(platform::Window* ownerWindow,
                                                     DirtyDecisionAction action)
        -> Result<void>;
    [[nodiscard]] auto RequestApplicationQuit(app::EngineContext& engine, const char* operation)
        -> Result<void>;

    void RecordPendingCloseError(std::string message);
    void RecordPendingDocumentActionError(std::string message);

    DocumentControllerDesc desc_{};
    std::uint64_t frameSerial_ = 0;
    std::optional<PendingCloseState> pendingClose_;
    std::optional<PendingDocumentActionState> pendingDocumentAction_;
    std::optional<PendingNativeDialogState> pendingNativeDialog_;
    std::optional<CloseRequestSource> closeDeferredByNativeDialog_;
};

} // namespace duct::editor
