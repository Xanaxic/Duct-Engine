#pragma once

#include "editor-app/app/workbench/document/editor_dirty_document_state.h"
#include "editor-app/app/workbench/document/editor_scene_document_controller.h"

#include "engine/application/render_path.h"
#include "engine/core/error/result.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace duct::app {
struct EngineContext;
} // namespace duct::app

namespace duct::editor_framework {
class EditorDocumentRegistry;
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

struct EditorProjectSession;
struct EditorSceneBinding;
class EditorSceneDocument;

struct EditorDocumentControllerDesc {
    editor_framework::EditorDocumentRegistry* documents = nullptr;
    editor_framework::EditContext* editContext = nullptr;
    const scene::SceneSerializer* serializer = nullptr;
    EditorSceneBinding* binding = nullptr;
    const EditorProjectSession* projectSession = nullptr;
};

class EditorDocumentController {
  public:
    [[nodiscard]] auto Initialize(EditorDocumentControllerDesc desc) -> Result<void>;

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

    [[nodiscard]] auto RequestClose(EditorCloseRequestSource source)
        -> Result<app::CloseDecision>;

    [[nodiscard]] auto CompletePendingClose(app::EngineContext& engine,
                                            EditorPendingCloseAction action) -> Result<void>;

    [[nodiscard]] auto CompletePendingDirtyDecision(app::EngineContext& engine,
                                                    EditorDirtyDecisionAction action)
        -> Result<void>;

    [[nodiscard]] auto PendingClose() const noexcept
        -> const std::optional<EditorPendingCloseState>&;

    [[nodiscard]] auto PendingDocumentAction() const noexcept
        -> const std::optional<EditorPendingDocumentActionState>&;

    [[nodiscard]] auto HasUnsavedDocument() const noexcept -> bool;
    [[nodiscard]] auto CanSaveSceneNow() const noexcept -> bool;

  private:
    [[nodiscard]] auto Validate() const -> Result<void>;
    [[nodiscard]] auto ResolveSceneWorld(scene::SceneWorld* sceneWorldOverride) const
        -> scene::SceneWorld*;
    [[nodiscard]] auto MakeSceneDocumentController(scene::SceneWorld* sceneWorldOverride = nullptr)
        -> EditorSceneDocumentController;
    [[nodiscard]] auto ActiveSceneDocumentForDialog() const -> Result<EditorSceneDocument*>;
    [[nodiscard]] auto BuildSaveSceneDialogDesc(platform::Window& ownerWindow)
        -> Result<platform::NativeFileDialogDesc>;
    [[nodiscard]] auto BuildOpenSceneDialogDesc(platform::Window& ownerWindow)
        -> Result<platform::NativeFileDialogDesc>;
    [[nodiscard]] auto CompletePendingDocumentAction(platform::Window* ownerWindow,
                                                     EditorDirtyDecisionAction action)
        -> Result<void>;
    [[nodiscard]] auto RequestApplicationQuit(app::EngineContext& engine,
                                              const char* operation) -> Result<void>;

    void RecordPendingCloseError(std::string message);
    void RecordPendingDocumentActionError(std::string message);

    EditorDocumentControllerDesc desc_{};
    std::uint64_t frameSerial_ = 0;
    std::optional<EditorPendingCloseState> pendingClose_;
    std::optional<EditorPendingDocumentActionState> pendingDocumentAction_;
};

} // namespace duct::editor
