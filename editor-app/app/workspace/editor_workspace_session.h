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
} // namespace duct::editor

namespace duct::editor::workspace {

struct PersistenceSnapshot {
    AcceptedState acceptedState;
    std::uint64_t revision = 0;
};

struct FloatingWindowPlacement {
    FloatingWindowId window;
    LogicalRect logicalRect;
};

class Session final {
  public:
    Session(const Session&) = delete;
    auto operator=(const Session&) -> Session& = delete;
    Session(Session&&) noexcept = default;
    auto operator=(Session&&) noexcept -> Session& = default;

    [[nodiscard]] static auto Create(workspace::AcceptedState accepted,
                                     const FrozenPaneRegistry& paneRegistry) -> Result<Session>;

    [[nodiscard]] auto AcceptedState() const noexcept -> const workspace::AcceptedState& {
        return accepted_;
    }
    [[nodiscard]] auto Feedback() const noexcept -> FeedbackView {
        const auto* paneTab = std::get_if<PaneTabGesture>(&gesture_);
        const auto* bottomStrip = std::get_if<BottomStripSpanGesture>(&gesture_);
        const auto* groupDrag = std::get_if<PaneGroupDragGesture>(&gesture_);
        const auto* resize = std::get_if<ResizeGesture>(&gesture_);
        return FeedbackView(paneTab == nullptr ? nullptr : &paneTab->feedback,
                            bottomStrip == nullptr ? nullptr : &bottomStrip->feedback,
                            groupDrag == nullptr ? nullptr : &groupDrag->feedback,
                            resize == nullptr ? nullptr : &resize->feedback);
    }
    [[nodiscard]] auto Revision() const noexcept -> std::uint64_t { return revision_; }
    [[nodiscard]] auto PersistenceDirty() const noexcept -> bool { return persistenceDirty_; }

    // Frozen facts for this Commit. Only some intents need geometry, pane keys, or metrics.
    struct ApplyIntentDesc {
        const Geometry* geometry = nullptr;
        const SceneWorkspacePaneKeys* paneKeys = nullptr;
        const SceneWorkspaceLayoutMetrics* metrics = nullptr;
    };

    // Clang/gcc reject a defaulted ApplyIntentDesc argument inside this class definition because
    // its default member initializers are needed before Session is complete; overloads keep the
    // same call sites without the non-portable default argument.
    [[nodiscard]] auto Apply(const Intent& intent) -> Result<void>;
    [[nodiscard]] auto Apply(const Intent& intent, const ApplyIntentDesc& desc) -> Result<void>;
    [[nodiscard]] auto Apply(std::span<const Intent> intents) -> Result<void>;
    [[nodiscard]] auto Apply(std::span<const Intent> intents, const ApplyIntentDesc& desc)
        -> Result<void>;

    [[nodiscard]] auto ActivatePaneTab(const ActivatePaneTabIntent& intent) -> Result<void>;
    [[nodiscard]] auto ClosePane(const ClosePaneIntent& intent, const Geometry& geometry)
        -> Result<void>;
    [[nodiscard]] auto ShowPane(const ShowPaneIntent& intent, const Geometry& geometry,
                                const SceneWorkspacePaneKeys& paneKeys) -> Result<void>;
    [[nodiscard]] auto ResetWorkspace(const ResetLayoutIntent& intent, const Geometry& geometry,
                                      const SceneWorkspacePaneKeys& paneKeys,
                                      const SceneWorkspaceLayoutMetrics& metrics) -> Result<void>;
    [[nodiscard]] auto PressResize(const PressResizeIntent& intent, const Geometry& geometry)
        -> Result<void>;
    [[nodiscard]] auto MoveResize(const MoveResizeIntent& intent) -> Result<void>;
    void ReleaseResize(const ReleaseResizeIntent& intent);
    [[nodiscard]] auto PressPaneTab(const PressPaneTabIntent& intent) -> Result<void>;
    [[nodiscard]] auto MovePaneTab(const MovePaneTabIntent& intent,
                                   const Geometry* geometry = nullptr) -> Result<void>;
    [[nodiscard]] auto ReleasePaneTab(const ReleasePaneTabIntent& intent,
                                      const Geometry* geometry = nullptr) -> Result<void>;
    [[nodiscard]] auto PressBottomStripSpanGrip(const PressBottomStripSpanGripIntent& intent)
        -> Result<void>;
    [[nodiscard]] auto MoveBottomStripSpanGrip(const MoveBottomStripSpanGripIntent& intent,
                                               const Geometry& geometry) -> Result<void>;
    [[nodiscard]] auto ReleaseBottomStripSpanGrip(const ReleaseBottomStripSpanGripIntent& intent)
        -> Result<void>;
    [[nodiscard]] auto PressPaneGroupDrag(const PressPaneGroupDragIntent& intent) -> Result<void>;
    [[nodiscard]] auto MovePaneGroupDrag(const MovePaneGroupDragIntent& intent,
                                         const Geometry* geometry = nullptr) -> Result<void>;
    [[nodiscard]] auto ReleasePaneGroupDrag(const ReleasePaneGroupDragIntent& intent,
                                            const Geometry* geometry = nullptr) -> Result<void>;
    [[nodiscard]] auto CloseFloatingWindow(const CloseFloatingWindowIntent& intent) -> Result<void>;
    [[nodiscard]] auto
    UpdateFloatingWindowPlacements(std::span<const FloatingWindowPlacement> placements)
        -> Result<void>;
    void CancelWorkspaceGesture() noexcept;
    [[nodiscard]] auto SetContextDeckExpanded(const SetContextDeckExpandedIntent& intent,
                                              const Geometry& geometry) -> Result<void>;
    [[nodiscard]] auto SetBottomStripCollapsed(const SetBottomStripCollapsedIntent& intent,
                                               const Geometry& geometry) -> Result<void>;

    [[nodiscard]] auto CreatePersistenceSnapshot() const -> PersistenceSnapshot;
    [[nodiscard]] auto AcknowledgePersistenceWrite(std::uint64_t persistedRevision) -> Result<void>;

  private:
    struct PreparedPaneTabReorder {
        workspace::AcceptedState candidate;
        std::size_t destinationIndex = 0;
    };

    struct PreparedPaneSplit {
        workspace::AcceptedState candidate;
        SceneDockTarget target;
    };

    struct PreparedPaneInsert {
        workspace::AcceptedState candidate;
        NodeId destinationPaneGroup;
        std::size_t destinationIndex = 0;
    };

    using PreparedPaneAction =
        std::variant<PreparedPaneTabReorder, PreparedPaneInsert, PreparedPaneSplit>;

    struct PaneLeafDockGestureHit {
        NodeId paneGroup;
    };

    struct ViewportDockGestureHit {};

    using DockGestureHit = std::variant<PaneLeafDockGestureHit, ViewportDockGestureHit>;

    struct PaneTabGesture {
        PaneTabGestureFeedback feedback{};
        LogicalPoint pressPointer{};
        float dragThreshold = 0.0F;
        std::uint64_t baseRevision = 0;
        std::optional<PreparedPaneAction> preparedAction{};
    };

    struct PreparedBottomStripCoverage {
        BottomStripCoverage coverage;
        workspace::AcceptedState candidate;
        DockPreviewGeometry preview;
    };

    struct BottomStripSpanGesture {
        BottomStripSpanGestureFeedback feedback{};
        LogicalPoint pressPointer{};
        float dragThreshold = 0.0F;
        float holdDurationSeconds = 0.0F;
        std::uint64_t baseRevision = 0;
        std::optional<PreparedBottomStripCoverage> preparedCoverage{};
    };

    struct PaneGroupDragGesture {
        PaneGroupDragGestureFeedback feedback{};
        LogicalPoint pressPointer{};
        float dragThreshold = 0.0F;
        std::uint64_t baseRevision = 0;
        std::optional<PreparedPaneAction> preparedAction{};
    };

    struct ResizeGesture {
        ResizeFeedback feedback;
        workspace::AcceptedState baseAccepted;
        Geometry baseGeometry;
        LogicalPoint pressPointer;
        SizeTier sizeTier = SizeTier::UsableMinimum;
    };

    struct PaneDragProposal {
        std::optional<std::size_t> destinationIndex{};
        std::optional<NodeId> destinationPaneGroup{};
        std::vector<DockTargetGeometry> dockTargets{};
        std::optional<SceneDockTarget> highlightedTarget{};
        std::optional<DockPreviewGeometry> preview{};
        std::optional<PreparedPaneAction> preparedAction{};
    };

    [[nodiscard]] auto ResolvePaneTabProposal(const MovePaneTabIntent& intent,
                                              const Geometry* geometry,
                                              const PaneTabGesture& gesture) const
        -> Result<PaneDragProposal>;

    [[nodiscard]] auto ResolveHostDock(const Geometry& geometry, NodeId sourceGroup,
                                       std::span<const PaneStableKey> movingPanes, bool moveGroup,
                                       LogicalPoint pointer) const -> Result<PaneDragProposal>;

    [[nodiscard]] auto ResolvePaneDock(const Geometry& geometry, NodeId sourceGroup,
                                       std::span<const PaneStableKey> movingPanes, bool moveGroup,
                                       NodeId hoveredGroup, LogicalPoint pointer) const
        -> Result<PaneDragProposal>;

    [[nodiscard]] auto PrepareBottomStripCoverage(BottomStripCoverage coverage,
                                                  const Geometry& geometry) const
        -> Result<PreparedBottomStripCoverage>;

    Session(workspace::AcceptedState accepted, const FrozenPaneRegistry& paneRegistry);

    [[nodiscard]] auto AcceptCandidate(workspace::AcceptedState candidate) -> Result<void>;
    [[nodiscard]] auto AdvanceAcceptedState(workspace::AcceptedState candidate) -> Result<void>;
    [[nodiscard]] auto AcceptValidatedCandidate(workspace::AcceptedState candidate,
                                                const Geometry& geometry, SizeTier sizeTier,
                                                std::optional<NodeId> discardedRoot = std::nullopt)
        -> Result<void>;
    [[nodiscard]] auto
    CommitPreparedPaneAction(std::optional<PreparedPaneAction>& action,
                             const std::optional<std::size_t>& destinationIndex,
                             const std::optional<NodeId>& destinationPaneGroup,
                             const std::optional<SceneDockTarget>& highlightedTarget)
        -> std::optional<workspace::AcceptedState>;
    [[nodiscard]] auto ApplyResizeCandidate(workspace::AcceptedState candidate) -> Result<void>;
    [[nodiscard]] auto ResolvePaneGroupProposal(const MovePaneGroupDragIntent& intent,
                                                const Geometry* geometry,
                                                const PaneGroupDragGesture& gesture) const
        -> Result<PaneDragProposal>;

    [[nodiscard]] auto DetachPaneTab(const PaneTabGesture& gesture, LogicalPoint pointer,
                                     const Geometry& geometry) -> Result<void>;
    [[nodiscard]] auto DetachPaneGroup(const PaneGroupDragGesture& gesture, LogicalPoint pointer,
                                       const Geometry& geometry) -> Result<void>;
    [[nodiscard]] auto AllocateFloatingWindowId() -> Result<FloatingWindowId>;

    [[nodiscard]] static auto ResolveDockGestureHit(const Layout& layout, const Geometry& geometry,
                                                    LogicalPoint pointer, HostId pointerHost,
                                                    const FrozenPaneRegistry& paneRegistry,
                                                    PaneCategory movingCategory)
        -> Result<std::optional<DockGestureHit>>;

    const FrozenPaneRegistry* paneRegistry_ = nullptr;
    workspace::AcceptedState accepted_;
    std::variant<std::monostate, PaneTabGesture, BottomStripSpanGesture, PaneGroupDragGesture,
                 ResizeGesture>
        gesture_;
    std::uint64_t revision_ = 0;
    std::uint64_t nextFloatingWindowId_ = 1;
    bool persistenceDirty_ = false;
};

} // namespace duct::editor::workspace
