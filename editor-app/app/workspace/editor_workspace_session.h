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

class FrozenEditorPaneRegistry;
struct SceneWorkspacePaneKeys;
struct EditorSceneWorkspaceLayoutMetrics;

struct EditorWorkspacePersistenceSnapshot {
    EditorWorkspaceAcceptedState acceptedState;
    std::uint64_t revision = 0;
};

struct EditorFloatingWindowPlacement {
    EditorFloatingWindowId window;
    EditorWorkspaceLogicalRect logicalRect;
};

class EditorWorkspaceSession final {
  public:
    EditorWorkspaceSession(const EditorWorkspaceSession&) = delete;
    auto operator=(const EditorWorkspaceSession&) -> EditorWorkspaceSession& = delete;
    EditorWorkspaceSession(EditorWorkspaceSession&&) noexcept = default;
    auto operator=(EditorWorkspaceSession&&) noexcept -> EditorWorkspaceSession& = default;

    [[nodiscard]] static auto Create(EditorWorkspaceAcceptedState accepted,
                                     const FrozenEditorPaneRegistry& paneRegistry)
        -> Result<EditorWorkspaceSession>;

    [[nodiscard]] auto AcceptedState() const noexcept -> const EditorWorkspaceAcceptedState& {
        return accepted_;
    }
    [[nodiscard]] auto Feedback() const noexcept -> EditorWorkspaceFeedbackView {
        const auto* paneTab = std::get_if<PaneTabGesture>(&gesture_);
        const auto* bottomStrip = std::get_if<BottomStripSpanGesture>(&gesture_);
        const auto* groupDrag = std::get_if<PaneGroupDragGesture>(&gesture_);
        const auto* resize = std::get_if<ResizeGesture>(&gesture_);
        return EditorWorkspaceFeedbackView(paneTab == nullptr ? nullptr : &paneTab->feedback,
                                           bottomStrip == nullptr ? nullptr
                                                                  : &bottomStrip->feedback,
                                           groupDrag == nullptr ? nullptr : &groupDrag->feedback,
                                           resize == nullptr ? nullptr : &resize->feedback);
    }
    [[nodiscard]] auto Revision() const noexcept -> std::uint64_t { return revision_; }
    [[nodiscard]] auto PersistenceDirty() const noexcept -> bool { return persistenceDirty_; }

    [[nodiscard]] auto ActivatePaneTab(const EditorActivatePaneTabIntent& intent) -> Result<void>;
    [[nodiscard]] auto ClosePane(const EditorClosePaneIntent& intent,
                                 const EditorWorkspaceGeometry& geometry) -> Result<void>;
    [[nodiscard]] auto ShowPane(const EditorShowPaneIntent& intent,
                                const EditorWorkspaceGeometry& geometry,
                                const SceneWorkspacePaneKeys& paneKeys) -> Result<void>;
    [[nodiscard]] auto ResetWorkspace(const EditorResetWorkspaceIntent& intent,
                                      const EditorWorkspaceGeometry& geometry,
                                      const SceneWorkspacePaneKeys& paneKeys,
                                      const EditorSceneWorkspaceLayoutMetrics& metrics)
        -> Result<void>;
    [[nodiscard]] auto PressResize(const EditorPressWorkspaceResizeIntent& intent,
                                   const EditorWorkspaceGeometry& geometry) -> Result<void>;
    [[nodiscard]] auto MoveResize(const EditorMoveWorkspaceResizeIntent& intent) -> Result<void>;
    [[nodiscard]] auto ReleaseResize(const EditorReleaseWorkspaceResizeIntent& intent)
        -> Result<void>;
    [[nodiscard]] auto PressPaneTab(const EditorPressPaneTabIntent& intent) -> Result<void>;
    [[nodiscard]] auto MovePaneTab(const EditorMovePaneTabIntent& intent,
                                   const EditorWorkspaceGeometry* geometry = nullptr)
        -> Result<void>;
    [[nodiscard]] auto ReleasePaneTab(const EditorReleasePaneTabIntent& intent,
                                      const EditorWorkspaceGeometry* geometry = nullptr)
        -> Result<void>;
    [[nodiscard]] auto PressBottomStripSpanGrip(const EditorPressBottomStripSpanGripIntent& intent)
        -> Result<void>;
    [[nodiscard]] auto MoveBottomStripSpanGrip(const EditorMoveBottomStripSpanGripIntent& intent,
                                               const EditorWorkspaceGeometry& geometry)
        -> Result<void>;
    [[nodiscard]] auto
    ReleaseBottomStripSpanGrip(const EditorReleaseBottomStripSpanGripIntent& intent)
        -> Result<void>;
    [[nodiscard]] auto PressPaneGroupDrag(const EditorPressPaneGroupDragIntent& intent)
        -> Result<void>;
    [[nodiscard]] auto MovePaneGroupDrag(const EditorMovePaneGroupDragIntent& intent,
                                         const EditorWorkspaceGeometry* geometry = nullptr)
        -> Result<void>;
    [[nodiscard]] auto ReleasePaneGroupDrag(const EditorReleasePaneGroupDragIntent& intent,
                                            const EditorWorkspaceGeometry* geometry = nullptr)
        -> Result<void>;
    [[nodiscard]] auto CloseFloatingWindow(const EditorCloseFloatingWindowIntent& intent)
        -> Result<void>;
    [[nodiscard]] auto
    UpdateFloatingWindowPlacements(std::span<const EditorFloatingWindowPlacement> placements)
        -> Result<void>;
    void CancelWorkspaceGesture() noexcept;
    [[nodiscard]] auto SetContextDeckExpanded(const EditorSetContextDeckExpandedIntent& intent,
                                              const EditorWorkspaceGeometry& geometry)
        -> Result<void>;
    [[nodiscard]] auto SetBottomStripCollapsed(const EditorSetBottomStripCollapsedIntent& intent,
                                               const EditorWorkspaceGeometry& geometry)
        -> Result<void>;

    [[nodiscard]] auto CreatePersistenceSnapshot() const -> EditorWorkspacePersistenceSnapshot;
    [[nodiscard]] auto AcknowledgePersistenceWrite(std::uint64_t persistedRevision) -> Result<void>;

  private:
    struct PreparedPaneTabReorder {
        EditorWorkspaceAcceptedState candidate;
        std::size_t destinationIndex = 0;
    };

    struct PreparedPaneSplit {
        EditorWorkspaceAcceptedState candidate;
        SceneDockTarget target;
    };

    struct PreparedPaneInsert {
        EditorWorkspaceAcceptedState candidate;
        EditorWorkspaceNodeId destinationPaneGroup;
        std::size_t destinationIndex = 0;
    };

    using PreparedPaneAction =
        std::variant<PreparedPaneTabReorder, PreparedPaneInsert, PreparedPaneSplit>;

    struct PaneLeafDockGestureHit {
        EditorWorkspaceNodeId paneGroup;
    };

    struct ViewportDockGestureHit {};

    using DockGestureHit = std::variant<PaneLeafDockGestureHit, ViewportDockGestureHit>;

    struct PaneTabGesture {
        EditorPaneTabGestureFeedback feedback{};
        EditorWorkspaceLogicalPoint pressPointer{};
        float dragThreshold = 0.0F;
        std::uint64_t baseRevision = 0;
        std::optional<PreparedPaneAction> preparedAction{};
    };

    struct PreparedBottomStripCoverage {
        EditorBottomStripCoverage coverage;
        EditorWorkspaceAcceptedState candidate;
        EditorWorkspaceDockPreviewGeometry preview;
    };

    struct BottomStripSpanGesture {
        EditorBottomStripSpanGestureFeedback feedback{};
        EditorWorkspaceLogicalPoint pressPointer{};
        float dragThreshold = 0.0F;
        float holdDurationSeconds = 0.0F;
        std::uint64_t baseRevision = 0;
        std::optional<PreparedBottomStripCoverage> preparedCoverage{};
    };

    struct PaneGroupDragGesture {
        EditorPaneGroupDragGestureFeedback feedback{};
        EditorWorkspaceLogicalPoint pressPointer{};
        float dragThreshold = 0.0F;
        std::uint64_t baseRevision = 0;
        std::optional<PreparedPaneAction> preparedAction{};
    };

    struct ResizeGesture {
        EditorWorkspaceResizeFeedback feedback;
        EditorWorkspaceAcceptedState baseAccepted;
        EditorWorkspaceGeometry baseGeometry;
        EditorWorkspaceLogicalPoint pressPointer;
        EditorWorkspaceSizeTier sizeTier = EditorWorkspaceSizeTier::UsableMinimum;
    };

    struct PaneDragProposal {
        std::optional<std::size_t> destinationIndex{};
        std::optional<EditorWorkspaceNodeId> destinationPaneGroup{};
        std::vector<EditorWorkspaceDockTargetGeometry> dockTargets{};
        std::optional<SceneDockTarget> highlightedTarget{};
        std::optional<EditorWorkspaceDockPreviewGeometry> preview{};
        std::optional<PreparedPaneAction> preparedAction{};
    };

    [[nodiscard]] auto ResolvePaneTabProposal(const EditorMovePaneTabIntent& intent,
                                              const EditorWorkspaceGeometry* geometry,
                                              const PaneTabGesture& gesture) const
        -> Result<PaneDragProposal>;

    [[nodiscard]] auto ResolveHostDock(const EditorWorkspaceGeometry& geometry,
                                       EditorWorkspaceNodeId sourceGroup,
                                       std::span<const EditorPaneStableKey> movingPanes,
                                       bool moveGroup, EditorWorkspaceLogicalPoint pointer) const
        -> Result<PaneDragProposal>;

    [[nodiscard]] auto
    ResolvePaneDock(const EditorWorkspaceGeometry& geometry, EditorWorkspaceNodeId sourceGroup,
                    std::span<const EditorPaneStableKey> movingPanes, bool moveGroup,
                    EditorWorkspaceNodeId hoveredGroup, EditorWorkspaceLogicalPoint pointer) const
        -> Result<PaneDragProposal>;

    [[nodiscard]] auto PrepareBottomStripCoverage(EditorBottomStripCoverage coverage,
                                                  const EditorWorkspaceGeometry& geometry) const
        -> Result<PreparedBottomStripCoverage>;

    EditorWorkspaceSession(EditorWorkspaceAcceptedState accepted,
                           const FrozenEditorPaneRegistry& paneRegistry);

    [[nodiscard]] auto AcceptCandidate(EditorWorkspaceAcceptedState candidate) -> Result<void>;
    [[nodiscard]] auto ApplyResizeCandidate(EditorWorkspaceAcceptedState candidate) -> Result<void>;
    [[nodiscard]] auto ResolvePaneGroupProposal(const EditorMovePaneGroupDragIntent& intent,
                                                const EditorWorkspaceGeometry* geometry,
                                                const PaneGroupDragGesture& gesture) const
        -> Result<PaneDragProposal>;

    [[nodiscard]] auto DetachPaneTab(const PaneTabGesture& gesture,
                                     EditorWorkspaceLogicalPoint pointer,
                                     const EditorWorkspaceGeometry& geometry) -> Result<void>;
    [[nodiscard]] auto DetachPaneGroup(const PaneGroupDragGesture& gesture,
                                       EditorWorkspaceLogicalPoint pointer,
                                       const EditorWorkspaceGeometry& geometry) -> Result<void>;
    [[nodiscard]] auto AllocateFloatingWindowId() -> Result<EditorFloatingWindowId>;

    [[nodiscard]] static auto ResolveDockGestureHit(const EditorWorkspaceLayout& layout,
                                                    const EditorWorkspaceGeometry& geometry,
                                                    EditorWorkspaceLogicalPoint pointer,
                                                    EditorWorkspaceHostId pointerHost,
                                                    const FrozenEditorPaneRegistry& paneRegistry,
                                                    EditorPaneCategory movingCategory)
        -> Result<std::optional<DockGestureHit>>;

    const FrozenEditorPaneRegistry* paneRegistry_ = nullptr;
    EditorWorkspaceAcceptedState accepted_;
    std::variant<std::monostate, PaneTabGesture, BottomStripSpanGesture, PaneGroupDragGesture,
                 ResizeGesture>
        gesture_;
    std::uint64_t revision_ = 0;
    std::uint64_t nextFloatingWindowId_ = 1;
    bool persistenceDirty_ = false;
};

} // namespace duct::editor
