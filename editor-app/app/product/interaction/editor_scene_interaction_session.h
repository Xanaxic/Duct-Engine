#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/scene_entity_id.h"

#include <cstdint>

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

// SC-1 owns the product cancel barrier only. Gizmo/Inspector states are added by the batches
// that first consume them on the default product path.
class EditorSceneInteractionSession final {
  public:
    [[nodiscard]] auto Kind() const noexcept -> EditorInteractionKind;
    [[nodiscard]] auto IsActive() const noexcept -> bool;
    [[nodiscard]] auto Identity() const noexcept -> const EditorInteractionIdentity*;
    [[nodiscard]] auto OwnerObservedThisFrame() const noexcept -> bool;

    void ResetHeartbeat() noexcept;
    void ObserveOwner() noexcept;

    [[nodiscard]] auto Cancel(EditorInteractionCancelReason reason) -> Result<void>;

  private:
    bool observedThisFrame_ = false;
};

} // namespace duct::editor
