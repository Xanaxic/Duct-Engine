#pragma once

#include "editor_workspace_intent.h"

#include <optional>
#include <vector>

namespace duct::editor {

enum class EditorWorkspaceGestureState : std::uint8_t {
    Pressed,
    Dragging,
};

struct EditorPaneTabGestureFeedback {
    EditorWorkspaceGestureState state = EditorWorkspaceGestureState::Pressed;
    EditorPaneStableKey pane{};
    EditorWorkspaceNodeId sourcePaneGroup{};
    EditorWorkspaceLogicalPoint pointer{};
    std::optional<std::size_t> destinationIndex{};
    std::optional<EditorWorkspaceNodeId> destinationPaneGroup{};
    std::vector<EditorWorkspaceDockTargetGeometry> dockTargets{};
    std::optional<SceneDockTarget> highlightedTarget{};
    std::optional<EditorWorkspaceDockPreviewGeometry> preview{};
};

struct EditorBottomStripSpanGestureFeedback {
    EditorWorkspaceGestureState state = EditorWorkspaceGestureState::Pressed;
    EditorWorkspaceLogicalPoint pointer{};
    std::vector<EditorBottomStripCoverageTargetGeometry> targets{};
    std::optional<EditorBottomStripCoverage> highlightedCoverage{};
    std::optional<EditorWorkspaceDockPreviewGeometry> preview{};
};

struct EditorPaneGroupDragGestureFeedback {
    EditorWorkspaceGestureState state = EditorWorkspaceGestureState::Pressed;
    EditorWorkspaceNodeId sourcePaneGroup{};
    EditorWorkspaceLogicalPoint pointer{};
    std::optional<std::size_t> destinationIndex{};
    std::optional<EditorWorkspaceNodeId> destinationPaneGroup{};
    std::vector<EditorWorkspaceDockTargetGeometry> dockTargets{};
    std::optional<SceneDockTarget> highlightedTarget{};
    std::optional<EditorWorkspaceDockPreviewGeometry> preview{};
};

struct EditorWorkspaceResizeFeedback {
    EditorWorkspaceResizeTarget target;
};

class EditorWorkspaceFeedbackView final {
  public:
    [[nodiscard]] auto IsPaneTabGestureActive() const noexcept -> bool {
        return paneTabGesture_ != nullptr;
    }
    [[nodiscard]] auto IsPaneTabPressed() const noexcept -> bool {
        return IsPaneTabGestureActive() &&
               paneTabGesture_->state == EditorWorkspaceGestureState::Pressed;
    }
    [[nodiscard]] auto IsPaneTabDragging() const noexcept -> bool {
        return IsPaneTabGestureActive() &&
               paneTabGesture_->state == EditorWorkspaceGestureState::Dragging;
    }
    [[nodiscard]] auto PaneTabGesture() const noexcept -> const EditorPaneTabGestureFeedback* {
        return paneTabGesture_;
    }
    [[nodiscard]] auto BottomStripSpanGesture() const noexcept
        -> const EditorBottomStripSpanGestureFeedback* {
        return bottomStripSpanGesture_;
    }
    [[nodiscard]] auto IsBottomStripSpanGestureActive() const noexcept -> bool {
        return bottomStripSpanGesture_ != nullptr;
    }
    [[nodiscard]] auto PaneGroupDragGesture() const noexcept
        -> const EditorPaneGroupDragGestureFeedback* {
        return paneGroupDragGesture_;
    }
    [[nodiscard]] auto IsPaneGroupDragGestureActive() const noexcept -> bool {
        return paneGroupDragGesture_ != nullptr;
    }
    [[nodiscard]] auto IsPaneGroupDragDragging() const noexcept -> bool {
        return IsPaneGroupDragGestureActive() &&
               paneGroupDragGesture_->state == EditorWorkspaceGestureState::Dragging;
    }
    [[nodiscard]] auto ResizeGesture() const noexcept -> const EditorWorkspaceResizeFeedback* {
        return resizeGesture_;
    }
    [[nodiscard]] auto IsResizeGestureActive() const noexcept -> bool {
        return resizeGesture_ != nullptr;
    }
    [[nodiscard]] auto IsWorkspaceGestureActive() const noexcept -> bool {
        return paneTabGesture_ != nullptr || bottomStripSpanGesture_ != nullptr ||
               paneGroupDragGesture_ != nullptr || resizeGesture_ != nullptr;
    }

  private:
    friend class EditorWorkspaceSession;

    explicit EditorWorkspaceFeedbackView(
        const EditorPaneTabGestureFeedback* paneTabGesture,
        const EditorBottomStripSpanGestureFeedback* bottomStripSpanGesture,
        const EditorPaneGroupDragGestureFeedback* paneGroupDragGesture,
        const EditorWorkspaceResizeFeedback* resizeGesture) noexcept
        : paneTabGesture_(paneTabGesture), bottomStripSpanGesture_(bottomStripSpanGesture),
          paneGroupDragGesture_(paneGroupDragGesture), resizeGesture_(resizeGesture) {}

    const EditorPaneTabGestureFeedback* paneTabGesture_ = nullptr;
    const EditorBottomStripSpanGestureFeedback* bottomStripSpanGesture_ = nullptr;
    const EditorPaneGroupDragGestureFeedback* paneGroupDragGesture_ = nullptr;
    const EditorWorkspaceResizeFeedback* resizeGesture_ = nullptr;
};

} // namespace duct::editor
