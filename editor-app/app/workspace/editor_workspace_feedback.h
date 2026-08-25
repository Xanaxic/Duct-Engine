#pragma once

#include "editor_workspace_intent.h"

#include <optional>
#include <vector>

namespace duct::editor {

enum class EditorPaneTabGestureState : std::uint8_t {
    Pressed,
    Dragging,
};

struct EditorPaneTabGestureFeedback {
    EditorPaneTabGestureState state = EditorPaneTabGestureState::Pressed;
    EditorPaneStableKey pane;
    EditorWorkspaceNodeId sourcePaneGroup;
    EditorWorkspaceLogicalPoint pointer;
    std::optional<std::size_t> destinationIndex;
    std::optional<EditorWorkspaceNodeId> destinationPaneGroup;
    std::vector<EditorWorkspaceDockTargetGeometry> dockTargets;
    std::optional<SceneDockTarget> highlightedTarget;
    std::optional<EditorWorkspaceDockPreviewGeometry> preview;
};

class EditorWorkspaceFeedbackView final {
  public:
    [[nodiscard]] auto IsPaneTabGestureActive() const noexcept -> bool {
        return paneTabGesture_.has_value();
    }
    [[nodiscard]] auto IsPaneTabPressed() const noexcept -> bool {
        return IsPaneTabGestureActive() &&
               paneTabGesture_->state == EditorPaneTabGestureState::Pressed;
    }
    [[nodiscard]] auto IsPaneTabDragging() const noexcept -> bool {
        return IsPaneTabGestureActive() &&
               paneTabGesture_->state == EditorPaneTabGestureState::Dragging;
    }
    [[nodiscard]] auto PaneTabGesture() const noexcept
        -> const std::optional<EditorPaneTabGestureFeedback>& {
        return paneTabGesture_;
    }

  private:
    friend class EditorWorkspaceSession;

    explicit EditorWorkspaceFeedbackView(
        const std::optional<EditorPaneTabGestureFeedback>& paneTabGesture) noexcept
        : paneTabGesture_(paneTabGesture) {}

    const std::optional<EditorPaneTabGestureFeedback>& paneTabGesture_;
};

} // namespace duct::editor
