#pragma once

#include "editor-app/app/product/projection/editor_inspector_projector.h"

#include "engine/core/error/result.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/scene/components/transform.h"
#include "engine/ui/editor_framework/editor_command.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_transaction.h"
#include "engine/ui/editor_surfaces/editor_ui_key.h"
#include "engine/ui/editor_widgets/editor_gizmo.h"

#include <cstdint>
#include <memory>
#include <optional>

namespace duct::editor_framework {
class IEditorDocument;
} // namespace duct::editor_framework

namespace duct::scene {
class SceneWorld;
} // namespace duct::scene

namespace duct::editor {

enum class EditorToolId : std::uint8_t {
    Select,
    Move,
    Rotate,
    Scale,
    Create,
};

enum class EditorInteractionKind : std::uint8_t {
    None,
    GizmoTransform,
    InspectorProperty,
};

enum class EditorInteractionCancelReason : std::uint8_t {
    Escape,
    PointerLeftControl,
    PointerCaptureLost,
    ViewportFocusLost,
    WindowFocusLost,
    SelectionChanging,
    ToolChanging,
    DocumentChanging,
    ModalOpening,
    FrameAborted,
    OwnerNotObserved,
    TargetInvalidated,
    PreviewFailed,
};

struct EditorInteractionIdentity {
    std::uint64_t leaseId = 0;
    std::uint64_t documentGeneration = 0;
    std::uint64_t selectionGeneration = 0;
    core::SceneEntityId entityId{};
};

struct EditorGizmoInteractionState {
    EditorInteractionIdentity identity{};
    editor_widgets::EditorGizmoOperation operation =
        editor_widgets::EditorGizmoOperation::Translate;
    scene::Transform before{};
    scene::Transform preview{};
    editor_framework::EditorTransaction transaction{};
    bool changed = false;
};

struct EditorInspectorInteractionState {
    EditorInteractionIdentity identity{};
    EditorUiKey key{};
    EditorInspectorPropertyAddress address{};
    editor_framework::EditorCommandMergeKey mergeKey{};
    editor_framework::IEditorDocument* document = nullptr;
    bool changed = false;
};

class EditorSceneInteractionSession final {
  public:
    [[nodiscard]] auto Kind() const noexcept -> EditorInteractionKind;
    [[nodiscard]] auto IsActive() const noexcept -> bool;
    [[nodiscard]] auto Identity() const noexcept -> const EditorInteractionIdentity*;
    [[nodiscard]] auto OwnerObservedThisFrame() const noexcept -> bool;
    [[nodiscard]] auto GizmoBefore() const noexcept -> const scene::Transform*;
    [[nodiscard]] auto GizmoOperation() const noexcept
        -> const editor_widgets::EditorGizmoOperation*;
    [[nodiscard]] auto InspectorKey() const noexcept -> const EditorUiKey*;
    [[nodiscard]] auto InspectorAddress() const noexcept -> const EditorInspectorPropertyAddress*;
    [[nodiscard]] auto AwaitingPointerRelease() const noexcept -> bool;

    void ResetHeartbeat() noexcept;
    void ObserveOwner() noexcept;
    void NotePointerReleased() noexcept;

    [[nodiscard]] auto BeginGizmo(EditorInteractionIdentity identity,
                                  editor_widgets::EditorGizmoOperation operation,
                                  scene::Transform before,
                                  editor_framework::IEditorDocument& document) -> Result<void>;
    [[nodiscard]] auto PreviewGizmo(scene::SceneWorld& world, const scene::Transform& candidate)
        -> Result<void>;
    [[nodiscard]] auto CommitGizmo(const scene::Transform& after) -> Result<void>;
    [[nodiscard]] auto FinishWithoutCommand() -> Result<void>;

    [[nodiscard]] auto BeginInspector(EditorInteractionIdentity identity, EditorUiKey key,
                                      EditorInspectorPropertyAddress address,
                                      editor_framework::IEditorDocument& document) -> Result<void>;
    [[nodiscard]] auto UpdateInspector(std::unique_ptr<editor_framework::IEditorCommand> command)
        -> Result<void>;
    [[nodiscard]] auto CommitInspector() -> Result<void>;

    [[nodiscard]] auto Cancel(EditorInteractionCancelReason reason) -> Result<void>;

  private:
    [[nodiscard]] auto HasActiveGesture() const noexcept -> bool;
    [[nodiscard]] auto ReleaseGizmo() -> Result<void>;
    [[nodiscard]] auto ReleaseInspector() -> Result<void>;

    std::optional<EditorGizmoInteractionState> gizmo_{};
    std::optional<EditorInspectorInteractionState> inspector_{};
    std::uint64_t nextLeaseId_ = 1;
    std::uint64_t nextMergeGestureId_ = 1;
    bool observedThisFrame_ = false;
    bool awaitingPointerRelease_ = false;
};

} // namespace duct::editor
