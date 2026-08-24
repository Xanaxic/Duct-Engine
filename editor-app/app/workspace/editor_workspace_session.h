#pragma once

#include "editor_workspace_accepted_state.h"
#include "editor_workspace_feedback.h"
#include "editor_workspace_geometry.h"
#include "editor_workspace_intent.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <vector>

namespace duct::editor {

class FrozenEditorPaneRegistry;
struct SceneWorkspacePaneKeys;
struct EditorSceneWorkspaceLayoutMetrics;

struct EditorWorkspaceInteractionState {
    std::optional<EditorWorkspaceDockScope> candidateScope;
    std::optional<EditorWorkspaceDockScope> activeScope;
    std::optional<std::chrono::steady_clock::time_point> candidateSince;
    std::vector<EditorWorkspaceDockTargetGeometry> targets;
    std::optional<SceneDockTarget> highlightedTarget;
    std::optional<EditorWorkspaceLogicalRect> previewRect;
};

struct EditorWorkspacePersistenceSnapshot {
    EditorWorkspaceAcceptedState acceptedState;
    std::uint64_t revision = 0;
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
    [[nodiscard]] auto InteractionState() const noexcept -> const EditorWorkspaceInteractionState& {
        return interaction_;
    }
    [[nodiscard]] auto DockFeedback() const noexcept -> EditorWorkspaceDockFeedbackView {
        return EditorWorkspaceDockFeedbackView(
            pendingPaneDock_.has_value(), interaction_.activeScope, interaction_.targets,
            interaction_.highlightedTarget, interaction_.previewRect);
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
    [[nodiscard]] auto ResizeSplit(const EditorResizeWorkspaceSplitIntent& intent,
                                   const EditorWorkspaceGeometry& geometry) -> Result<void>;
    [[nodiscard]] auto BeginPaneDock(const EditorBeginPaneDockIntent& intent) -> Result<void>;
    [[nodiscard]] auto UpdatePaneDock(const EditorUpdatePaneDockIntent& intent,
                                      const EditorWorkspaceGeometry& geometry) -> Result<void>;
    [[nodiscard]] auto CommitPaneDock(const EditorCommitPaneDockIntent& intent) -> Result<void>;
    void CancelPaneDock() noexcept;

    [[nodiscard]] auto CreatePersistenceSnapshot() const -> EditorWorkspacePersistenceSnapshot;
    [[nodiscard]] auto AcknowledgePersistenceWrite(std::uint64_t persistedRevision) -> Result<void>;

  private:
    struct PendingPaneDock {
        EditorPaneStableKey pane;
        EditorWorkspaceNodeId sourcePaneGroup;
        std::uint64_t baseRevision = 0;
    };

    struct PreparedPaneDock {
        EditorWorkspaceAcceptedState candidate;
        EditorWorkspaceLogicalRect exactPreviewRect;
        std::uint64_t baseRevision = 0;
        std::uint64_t geometryGeneration = 0;
    };

    EditorWorkspaceSession(EditorWorkspaceAcceptedState accepted,
                           const FrozenEditorPaneRegistry& paneRegistry);

    [[nodiscard]] auto RefreshDockFeedback(const EditorUpdatePaneDockIntent& intent,
                                           const EditorWorkspaceGeometry& geometry) -> Result<void>;
    [[nodiscard]] auto
    PreparePaneDock(const SceneDockTarget& target, const EditorWorkspaceGeometry& geometry,
                    EditorWorkspaceSizeTier sizeTier, std::uint64_t geometryGeneration) const
        -> Result<PreparedPaneDock>;
    [[nodiscard]] auto AcceptCandidate(EditorWorkspaceAcceptedState candidate) -> Result<void>;
    void ClearDockFeedback() noexcept;

    const FrozenEditorPaneRegistry* paneRegistry_ = nullptr;
    EditorWorkspaceAcceptedState accepted_;
    EditorWorkspaceInteractionState interaction_;
    std::optional<PendingPaneDock> pendingPaneDock_;
    std::optional<PreparedPaneDock> preparedPaneDock_;
    std::uint64_t revision_ = 0;
    bool persistenceDirty_ = false;
};

} // namespace duct::editor
