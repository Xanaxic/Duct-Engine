#pragma once

#include "editor_pane_identity.h"
#include "editor_workspace_accepted_state.h"
#include "editor_workspace_feedback.h"
#include "editor_workspace_geometry.h"
#include "editor_workspace_intent.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace duct::editor {

class FrozenPaneRegistry;
struct SceneWorkspacePaneKeys;
struct SceneWorkspaceLayoutMetrics;

struct WorkspacePersistenceSnapshot {
    WorkspaceAcceptedState acceptedState;
    std::uint64_t revision = 0;
};

struct FloatingWindowPlacement {
    FloatingWindowId window;
    WorkspaceLogicalRect logicalRect;
};

class WorkspaceSession final {
  public:
    WorkspaceSession(const WorkspaceSession&) = delete;
    auto operator=(const WorkspaceSession&) -> WorkspaceSession& = delete;
    WorkspaceSession(WorkspaceSession&&) noexcept = default;
    auto operator=(WorkspaceSession&&) noexcept -> WorkspaceSession& = default;

    [[nodiscard]] static auto Create(WorkspaceAcceptedState accepted,
                                     const FrozenPaneRegistry& paneRegistry)
        -> Result<WorkspaceSession>;

    [[nodiscard]] auto AcceptedState() const noexcept -> const WorkspaceAcceptedState& {
        return accepted_;
    }
    [[nodiscard]] auto Feedback() const noexcept -> WorkspaceFeedbackView {
        const auto* paneTab = std::get_if<PaneTabGesture>(&gesture_);
        const auto* bottomStrip = std::get_if<BottomStripSpanGesture>(&gesture_);
        const auto* groupDrag = std::get_if<PaneGroupDragGesture>(&gesture_);
        const auto* resize = std::get_if<ResizeGesture>(&gesture_);
        return WorkspaceFeedbackView(paneTab == nullptr ? nullptr : &paneTab->feedback,
                                           bottomStrip == nullptr ? nullptr
                                                                  : &bottomStrip->feedback,
                                           groupDrag == nullptr ? nullptr : &groupDrag->feedback,
                                           resize == nullptr ? nullptr : &resize->feedback);
    }
    [[nodiscard]] auto Revision() const noexcept -> std::uint64_t { return revision_; }
    [[nodiscard]] auto PersistenceDirty() const noexcept -> bool { return persistenceDirty_; }

    [[nodiscard]] auto ActivatePaneTab(const ActivatePaneTabIntent& intent) -> Result<void>;
    [[nodiscard]] auto ClosePane(const ClosePaneIntent& intent,
                                 const WorkspaceGeometry& geometry) -> Result<void>;
    [[nodiscard]] auto ShowPane(const ShowPaneIntent& intent,
                                const WorkspaceGeometry& geometry,
                                const SceneWorkspacePaneKeys& paneKeys) -> Result<void>;
    [[nodiscard]] auto ResetWorkspace(const ResetWorkspaceLayoutIntent& intent,
                                      const WorkspaceGeometry& geometry,
                                      const SceneWorkspacePaneKeys& paneKeys,
                                      const SceneWorkspaceLayoutMetrics& metrics)
        -> Result<void>;
    [[nodiscard]] auto PressResize(const PressWorkspaceResizeIntent& intent,
                                   const WorkspaceGeometry& geometry) -> Result<void>;
    [[nodiscard]] auto MoveResize(const MoveWorkspaceResizeIntent& intent) -> Result<void>;
    [[nodiscard]] auto ReleaseResize(const ReleaseWorkspaceResizeIntent& intent)
        -> Result<void>;
    [[nodiscard]] auto PressPaneTab(const PressPaneTabIntent& intent) -> Result<void>;
    [[nodiscard]] auto MovePaneTab(const MovePaneTabIntent& intent,
                                   const WorkspaceGeometry* geometry = nullptr)
        -> Result<void>;
    [[nodiscard]] auto ReleasePaneTab(const ReleasePaneTabIntent& intent,
                                      const WorkspaceGeometry* geometry = nullptr)
        -> Result<void>;
    [[nodiscard]] auto PressBottomStripSpanGrip(const PressBottomStripSpanGripIntent& intent)
        -> Result<void>;
    [[nodiscard]] auto MoveBottomStripSpanGrip(const MoveBottomStripSpanGripIntent& intent,
                                               const WorkspaceGeometry& geometry)
        -> Result<void>;
    [[nodiscard]] auto
    ReleaseBottomStripSpanGrip(const ReleaseBottomStripSpanGripIntent& intent)
        -> Result<void>;
    [[nodiscard]] auto PressPaneGroupDrag(const PressPaneGroupDragIntent& intent)
        -> Result<void>;
    [[nodiscard]] auto MovePaneGroupDrag(const MovePaneGroupDragIntent& intent,
                                         const WorkspaceGeometry* geometry = nullptr)
        -> Result<void>;
    [[nodiscard]] auto ReleasePaneGroupDrag(const ReleasePaneGroupDragIntent& intent,
                                            const WorkspaceGeometry* geometry = nullptr)
        -> Result<void>;
    [[nodiscard]] auto CloseFloatingWindow(const CloseFloatingWindowIntent& intent)
        -> Result<void>;
    [[nodiscard]] auto
    UpdateFloatingWindowPlacements(std::span<const FloatingWindowPlacement> placements)
        -> Result<void>;
    void CancelWorkspaceGesture() noexcept;
    [[nodiscard]] auto SetContextDeckExpanded(const SetContextDeckExpandedIntent& intent,
                                              const WorkspaceGeometry& geometry)
        -> Result<void>;
    [[nodiscard]] auto SetBottomStripCollapsed(const SetBottomStripCollapsedIntent& intent,
                                               const WorkspaceGeometry& geometry)
        -> Result<void>;

    [[nodiscard]] auto CreatePersistenceSnapshot() const -> WorkspacePersistenceSnapshot;
    [[nodiscard]] auto AcknowledgePersistenceWrite(std::uint64_t persistedRevision) -> Result<void>;

  private:
    struct PreparedPaneTabReorder {
        WorkspaceAcceptedState candidate;
        std::size_t destinationIndex = 0;
    };

    struct PreparedPaneSplit {
        WorkspaceAcceptedState candidate;
        SceneDockTarget target;
    };

    struct PreparedPaneInsert {
        WorkspaceAcceptedState candidate;
        WorkspaceNodeId destinationPaneGroup;
        std::size_t destinationIndex = 0;
    };

    using PreparedPaneAction =
        std::variant<PreparedPaneTabReorder, PreparedPaneInsert, PreparedPaneSplit>;

    struct PaneLeafDockGestureHit {
        WorkspaceNodeId paneGroup;
    };

    struct ViewportDockGestureHit {};

    using DockGestureHit = std::variant<PaneLeafDockGestureHit, ViewportDockGestureHit>;

    struct PaneTabGesture {
        PaneTabGestureFeedback feedback{};
        WorkspaceLogicalPoint pressPointer{};
        float dragThreshold = 0.0F;
        std::uint64_t baseRevision = 0;
        std::optional<PreparedPaneAction> preparedAction{};
    };

    struct PreparedBottomStripCoverage {
        BottomStripCoverage coverage;
        WorkspaceAcceptedState candidate;
        WorkspaceDockPreviewGeometry preview;
    };

    struct BottomStripSpanGesture {
        BottomStripSpanGestureFeedback feedback{};
        WorkspaceLogicalPoint pressPointer{};
        float dragThreshold = 0.0F;
        float holdDurationSeconds = 0.0F;
        std::uint64_t baseRevision = 0;
        std::optional<PreparedBottomStripCoverage> preparedCoverage{};
    };

    struct PaneGroupDragGesture {
        PaneGroupDragGestureFeedback feedback{};
        WorkspaceLogicalPoint pressPointer{};
        float dragThreshold = 0.0F;
        std::uint64_t baseRevision = 0;
        std::optional<PreparedPaneAction> preparedAction{};
    };

    struct ResizeGesture {
        WorkspaceResizeFeedback feedback;
        WorkspaceAcceptedState baseAccepted;
        WorkspaceGeometry baseGeometry;
        WorkspaceLogicalPoint pressPointer;
        WorkspaceSizeTier sizeTier = WorkspaceSizeTier::UsableMinimum;
    };

    struct PaneDragProposal {
        std::optional<std::size_t> destinationIndex{};
        std::optional<WorkspaceNodeId> destinationPaneGroup{};
        std::vector<WorkspaceDockTargetGeometry> dockTargets{};
        std::optional<SceneDockTarget> highlightedTarget{};
        std::optional<WorkspaceDockPreviewGeometry> preview{};
        std::optional<PreparedPaneAction> preparedAction{};
    };

    [[nodiscard]] auto ResolvePaneTabProposal(const MovePaneTabIntent& intent,
                                              const WorkspaceGeometry* geometry,
                                              const PaneTabGesture& gesture) const
        -> Result<PaneDragProposal>;

    [[nodiscard]] auto ResolveHostDock(const WorkspaceGeometry& geometry,
                                       WorkspaceNodeId sourceGroup,
                                       std::span<const PaneStableKey> movingPanes,
                                       bool moveGroup, WorkspaceLogicalPoint pointer) const
        -> Result<PaneDragProposal>;

    [[nodiscard]] auto
    ResolvePaneDock(const WorkspaceGeometry& geometry, WorkspaceNodeId sourceGroup,
                    std::span<const PaneStableKey> movingPanes, bool moveGroup,
                    WorkspaceNodeId hoveredGroup, WorkspaceLogicalPoint pointer) const
        -> Result<PaneDragProposal>;

    [[nodiscard]] auto PrepareBottomStripCoverage(BottomStripCoverage coverage,
                                                  const WorkspaceGeometry& geometry) const
        -> Result<PreparedBottomStripCoverage>;

    WorkspaceSession(WorkspaceAcceptedState accepted,
                           const FrozenPaneRegistry& paneRegistry);

    [[nodiscard]] auto AcceptCandidate(WorkspaceAcceptedState candidate) -> Result<void>;
    [[nodiscard]] auto ApplyResizeCandidate(WorkspaceAcceptedState candidate) -> Result<void>;
    [[nodiscard]] auto ResolvePaneGroupProposal(const MovePaneGroupDragIntent& intent,
                                                const WorkspaceGeometry* geometry,
                                                const PaneGroupDragGesture& gesture) const
        -> Result<PaneDragProposal>;

    [[nodiscard]] auto DetachPaneTab(const PaneTabGesture& gesture,
                                     WorkspaceLogicalPoint pointer,
                                     const WorkspaceGeometry& geometry) -> Result<void>;
    [[nodiscard]] auto DetachPaneGroup(const PaneGroupDragGesture& gesture,
                                       WorkspaceLogicalPoint pointer,
                                       const WorkspaceGeometry& geometry) -> Result<void>;
    [[nodiscard]] auto AllocateFloatingWindowId() -> Result<FloatingWindowId>;

    [[nodiscard]] static auto ResolveDockGestureHit(const WorkspaceLayout& layout,
                                                    const WorkspaceGeometry& geometry,
                                                    WorkspaceLogicalPoint pointer,
                                                    WorkspaceHostId pointerHost,
                                                    const FrozenPaneRegistry& paneRegistry,
                                                    PaneCategory movingCategory)
        -> Result<std::optional<DockGestureHit>>;

    const FrozenPaneRegistry* paneRegistry_ = nullptr;
    WorkspaceAcceptedState accepted_;
    std::variant<std::monostate, PaneTabGesture, BottomStripSpanGesture, PaneGroupDragGesture,
                 ResizeGesture>
        gesture_;
    std::uint64_t revision_ = 0;
    std::uint64_t nextFloatingWindowId_ = 1;
    bool persistenceDirty_ = false;
};

} // namespace duct::editor
