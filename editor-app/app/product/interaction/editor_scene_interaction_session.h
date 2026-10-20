#pragma once

#include "editor-app/app/product/projection/editor_inspector_projector.h"

#include "engine/core/error/result.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/scene/components/transform.h"
#include "engine/ui/editor_documents/set_transform_command.h"
#include "engine/ui/editor_framework/editor_command.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_transaction.h"
#include "engine/ui/editor_surfaces/editor_context_toolbar_surface.h"
#include "engine/ui/editor_surfaces/editor_ui_key.h"
#include "engine/ui/editor_widgets/editor_gizmo.h"

#include <cstdint>
#include <memory>
#include <optional>

namespace duct::editor_framework {
class IDocument;
} // namespace duct::editor_framework

namespace duct::scene {
class World;
} // namespace duct::scene

namespace duct::editor {

enum class ToolId : std::uint8_t {
    Select,
    Move,
    Rotate,
    Scale,
    Create,
};

enum class InteractionKind : std::uint8_t {
    None,
    GizmoTransform,
    InspectorProperty,
};

enum class InteractionCancelReason : std::uint8_t {
    Escape,
    PointerLeftControl,
    PointerCaptureLost,
    ViewportFocusLost,
    WindowFocusLost,
    SelectionChanging,
    ToolChanging,
    DocumentChanging,
    DocumentSaving,
    ModalOpening,
    FrameAborted,
    OwnerNotObserved,
    TargetInvalidated,
    PreviewFailed,
};

struct InteractionIdentity {
    std::uint64_t leaseId = 0;
    std::uint64_t documentGeneration = 0;
    std::uint64_t selectionGeneration = 0;
    core::SceneEntityId entityId{};
};

struct GizmoInteractionState {
    InteractionIdentity identity{};
    editor_widgets::GizmoOperation operation = editor_widgets::GizmoOperation::Translate;
    scene::Transform before{};
    scene::Transform preview{};
    math::float3 initialScale{};
    CoordinateSpace space = CoordinateSpace::World;
    std::vector<editor_documents::TransformTarget> targets;
    std::vector<editor_documents::TransformChange> changes;
    PivotPoint pivotPoint = PivotPoint::Median;
    editor_framework::Transaction transaction{};
    bool changed = false;
};

struct InspectorInteractionState {
    InteractionIdentity identity{};
    UiKey key{};
    InspectorPropertyAddress address{};
    editor_framework::CommandMergeKey mergeKey{};
    editor_framework::IDocument* document = nullptr;
    bool changed = false;
};

class SceneInteractionSession final {
  public:
    [[nodiscard]] auto Kind() const noexcept -> InteractionKind;
    [[nodiscard]] auto IsActive() const noexcept -> bool;
    [[nodiscard]] auto Identity() const noexcept -> const InteractionIdentity*;
    [[nodiscard]] auto OwnerObservedThisFrame() const noexcept -> bool;
    [[nodiscard]] auto GizmoPreview() const noexcept -> const scene::Transform*;
    [[nodiscard]] auto GizmoBefore() const noexcept -> const scene::Transform*;
    [[nodiscard]] auto GizmoOperation() const noexcept -> const editor_widgets::GizmoOperation*;
    [[nodiscard]] auto InspectorKey() const noexcept -> const UiKey*;
    [[nodiscard]] auto InspectorAddress() const noexcept -> const InspectorPropertyAddress*;
    [[nodiscard]] auto InspectorInputGeneration() const noexcept -> std::uint64_t {
        return inspectorInputGeneration_;
    }
    [[nodiscard]] auto AwaitingPointerRelease() const noexcept -> bool;

    void ResetHeartbeat() noexcept;
    void ObserveOwner() noexcept;
    void NotePointerReleased() noexcept;

    [[nodiscard]] auto BeginGizmo(InteractionIdentity identity,
                                  editor_widgets::GizmoOperation operation, scene::Transform before,
                                  editor_framework::IDocument& document, scene::World& world,
                                  std::span<const core::SceneEntityId> selected,
                                  PivotPoint pivotPoint, CoordinateSpace space) -> Result<void>;
    [[nodiscard]] auto PreviewGizmo(scene::World& world, const scene::Transform& candidate,
                                    math::float3 scaleDelta, bool uniformScale) -> Result<void>;
    [[nodiscard]] auto CommitGizmo() -> Result<void>;
    [[nodiscard]] auto FinishWithoutCommand() -> Result<void>;

    [[nodiscard]] auto BeginInspector(InteractionIdentity identity, UiKey key,
                                      InspectorPropertyAddress address,
                                      editor_framework::IDocument& document) -> Result<void>;
    [[nodiscard]] auto UpdateInspector(std::unique_ptr<editor_framework::ICommand> command)
        -> Result<void>;
    [[nodiscard]] auto CommitInspector() -> Result<void>;
    // The input itself has ended; rollback does not invalidate a replacement field in this frame.
    [[nodiscard]] auto CancelInspector() -> Result<void>;

    [[nodiscard]] auto Cancel(InteractionCancelReason reason) -> Result<void>;

  private:
    [[nodiscard]] auto HasActiveGesture() const noexcept -> bool;
    [[nodiscard]] auto ReleaseGizmo() -> Result<void>;

    std::optional<GizmoInteractionState> gizmo_{};
    std::optional<InspectorInteractionState> inspector_{};
    std::uint64_t nextLeaseId_ = 1;
    std::uint64_t nextMergeGestureId_ = 1;
    std::uint64_t inspectorInputGeneration_ = 0;
    bool observedThisFrame_ = false;
    bool awaitingPointerRelease_ = false;
};

} // namespace duct::editor
