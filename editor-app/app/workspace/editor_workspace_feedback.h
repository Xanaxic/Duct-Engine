#pragma once

#include "editor_workspace_intent.h"

#include <optional>
#include <vector>

namespace duct::editor::workspace {

enum class GestureState : std::uint8_t {
    Pressed,
    Dragging,
};

struct PaneTabGestureFeedback {
    GestureState state = GestureState::Pressed;
    PaneStableKey pane{};
    NodeId sourcePaneGroup{};
    LogicalPoint pointer{};
    std::optional<std::size_t> destinationIndex{};
    std::optional<NodeId> destinationPaneGroup{};
    std::vector<DockTargetGeometry> dockTargets{};
    std::optional<SceneDockTarget> highlightedTarget{};
    std::optional<DockPreviewGeometry> preview{};
};

struct BottomStripSpanGestureFeedback {
    GestureState state = GestureState::Pressed;
    LogicalPoint pointer{};
    std::vector<BottomStripCoverageTargetGeometry> targets{};
    std::optional<BottomStripCoverage> highlightedCoverage{};
    std::optional<DockPreviewGeometry> preview{};
};

struct PaneGroupDragGestureFeedback {
    GestureState state = GestureState::Pressed;
    NodeId sourcePaneGroup{};
    LogicalPoint pointer{};
    std::optional<std::size_t> destinationIndex{};
    std::optional<NodeId> destinationPaneGroup{};
    std::vector<DockTargetGeometry> dockTargets{};
    std::optional<SceneDockTarget> highlightedTarget{};
    std::optional<DockPreviewGeometry> preview{};
};

struct ResizeFeedback {
    ResizeTarget target;
};

class FeedbackView final {
  public:
    [[nodiscard]] auto IsPaneTabGestureActive() const noexcept -> bool {
        return paneTabGesture_ != nullptr;
    }
    [[nodiscard]] auto IsPaneTabPressed() const noexcept -> bool {
        return IsPaneTabGestureActive() && paneTabGesture_->state == GestureState::Pressed;
    }
    [[nodiscard]] auto IsPaneTabDragging() const noexcept -> bool {
        return IsPaneTabGestureActive() && paneTabGesture_->state == GestureState::Dragging;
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
               paneGroupDragGesture_->state == GestureState::Dragging;
    }
    [[nodiscard]] auto ResizeGesture() const noexcept -> const ResizeFeedback* {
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
    friend class Session;

    explicit FeedbackView(const PaneTabGestureFeedback* paneTabGesture,
                          const BottomStripSpanGestureFeedback* bottomStripSpanGesture,
                          const PaneGroupDragGestureFeedback* paneGroupDragGesture,
                          const ResizeFeedback* resizeGesture) noexcept
        : paneTabGesture_(paneTabGesture), bottomStripSpanGesture_(bottomStripSpanGesture),
          paneGroupDragGesture_(paneGroupDragGesture), resizeGesture_(resizeGesture) {}

    const PaneTabGestureFeedback* paneTabGesture_ = nullptr;
    const BottomStripSpanGestureFeedback* bottomStripSpanGesture_ = nullptr;
    const PaneGroupDragGestureFeedback* paneGroupDragGesture_ = nullptr;
    const ResizeFeedback* resizeGesture_ = nullptr;
};

} // namespace duct::editor::workspace
