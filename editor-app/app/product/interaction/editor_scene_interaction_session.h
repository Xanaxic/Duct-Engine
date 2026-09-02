#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/scene/components/transform.h"
#include "engine/ui/editor_framework/editor_transaction.h"
#include "engine/ui/editor_widgets/editor_gizmo.h"

#include <cstdint>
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

class EditorSceneInteractionSession final {
  public:
    [[nodiscard]] auto Kind() const noexcept -> EditorInteractionKind;
    [[nodiscard]] auto IsActive() const noexcept -> bool;
    [[nodiscard]] auto Identity() const noexcept -> const EditorInteractionIdentity*;
    [[nodiscard]] auto OwnerObservedThisFrame() const noexcept -> bool;
    [[nodiscard]] auto GizmoBefore() const noexcept -> const scene::Transform*;
    [[nodiscard]] auto GizmoOperation() const noexcept
        -> const editor_widgets::EditorGizmoOperation*;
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
    [[nodiscard]] auto Cancel(EditorInteractionCancelReason reason) -> Result<void>;

  private:
    [[nodiscard]] auto ReleaseGizmo() -> Result<void>;

    std::optional<EditorGizmoInteractionState> gizmo_{};
    std::uint64_t nextLeaseId_ = 1;
    bool observedThisFrame_ = false;
    bool awaitingPointerRelease_ = false;
};

} // namespace duct::editor
