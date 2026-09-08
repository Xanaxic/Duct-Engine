#pragma once

#include "editor_workspace_intent.h"

#include <optional>
#include <vector>

namespace duct::editor {

enum class WorkspaceGestureState : std::uint8_t {
    Pressed,
    Dragging,
};

struct PaneTabGestureFeedback {
    WorkspaceGestureState state = WorkspaceGestureState::Pressed;
    PaneStableKey pane{};
    WorkspaceNodeId sourcePaneGroup{};
    WorkspaceLogicalPoint pointer{};
    std::optional<std::size_t> destinationIndex{};
    std::optional<WorkspaceNodeId> destinationPaneGroup{};
    std::vector<WorkspaceDockTargetGeometry> dockTargets{};
    std::optional<SceneDockTarget> highlightedTarget{};
    std::optional<WorkspaceDockPreviewGeometry> preview{};
};

struct BottomStripSpanGestureFeedback {
    WorkspaceGestureState state = WorkspaceGestureState::Pressed;
    WorkspaceLogicalPoint pointer{};
    std::vector<BottomStripCoverageTargetGeometry> targets{};
    std::optional<BottomStripCoverage> highlightedCoverage{};
    std::optional<WorkspaceDockPreviewGeometry> preview{};
};

struct PaneGroupDragGestureFeedback {
    WorkspaceGestureState state = WorkspaceGestureState::Pressed;
    WorkspaceNodeId sourcePaneGroup{};
    WorkspaceLogicalPoint pointer{};
    std::optional<std::size_t> destinationIndex{};
    std::optional<WorkspaceNodeId> destinationPaneGroup{};
    std::vector<WorkspaceDockTargetGeometry> dockTargets{};
    std::optional<SceneDockTarget> highlightedTarget{};
    std::optional<WorkspaceDockPreviewGeometry> preview{};
};

struct WorkspaceResizeFeedback {
    WorkspaceResizeTarget target;
};

class WorkspaceFeedbackView final {
  public:
    [[nodiscard]] auto IsPaneTabGestureActive() const noexcept -> bool {
        return paneTabGesture_ != nullptr;
    }
    [[nodiscard]] auto IsPaneTabPressed() const noexcept -> bool {
        return IsPaneTabGestureActive() &&
               paneTabGesture_->state == WorkspaceGestureState::Pressed;
    }
    [[nodiscard]] auto IsPaneTabDragging() const noexcept -> bool {
        return IsPaneTabGestureActive() &&
               paneTabGesture_->state == WorkspaceGestureState::Dragging;
    }
    [[nodiscard]] auto PaneTabGesture() const noexcept -> const PaneTabGestureFeedback* {
        return paneTabGesture_;
    }
    [[nodiscard]] auto BottomStripSpanGesture() const noexcept
        -> const BottomStripSpanGestureFeedback* {
        return bottomStripSpanGesture_;
    }
    [[nodiscard]] auto IsBottomStripSpanGestureActive() const noexcept -> bool {
        return bottomStripSpanGesture_ != nullptr;
    }
    [[nodiscard]] auto PaneGroupDragGesture() const noexcept
        -> const PaneGroupDragGestureFeedback* {
        return paneGroupDragGesture_;
    }
    [[nodiscard]] auto IsPaneGroupDragGestureActive() const noexcept -> bool {
        return paneGroupDragGesture_ != nullptr;
    }
    [[nodiscard]] auto IsPaneGroupDragDragging() const noexcept -> bool {
        return IsPaneGroupDragGestureActive() &&
               paneGroupDragGesture_->state == WorkspaceGestureState::Dragging;
    }
    [[nodiscard]] auto ResizeGesture() const noexcept -> const WorkspaceResizeFeedback* {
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
    friend class WorkspaceSession;

    explicit WorkspaceFeedbackView(
        const PaneTabGestureFeedback* paneTabGesture,
        const BottomStripSpanGestureFeedback* bottomStripSpanGesture,
        const PaneGroupDragGestureFeedback* paneGroupDragGesture,
        const WorkspaceResizeFeedback* resizeGesture) noexcept
        : paneTabGesture_(paneTabGesture), bottomStripSpanGesture_(bottomStripSpanGesture),
          paneGroupDragGesture_(paneGroupDragGesture), resizeGesture_(resizeGesture) {}

    const PaneTabGestureFeedback* paneTabGesture_ = nullptr;
    const BottomStripSpanGestureFeedback* bottomStripSpanGesture_ = nullptr;
    const PaneGroupDragGestureFeedback* paneGroupDragGesture_ = nullptr;
    const WorkspaceResizeFeedback* resizeGesture_ = nullptr;
};

} // namespace duct::editor
