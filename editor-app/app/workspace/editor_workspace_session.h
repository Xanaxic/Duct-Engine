#pragma once

#include "editor_workspace_accepted_state.h"
#include "editor_workspace_feedback.h"
#include "editor_workspace_geometry.h"
#include "editor_workspace_intent.h"

#include <cstddef>
#include <cstdint>
#include <optional>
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
        return EditorWorkspaceFeedbackView(paneTabGesture_.has_value() ? &paneTabGesture_->feedback
                                                                       : nullptr);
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
    [[nodiscard]] auto PressPaneTab(const EditorPressPaneTabIntent& intent) -> Result<void>;
    [[nodiscard]] auto MovePaneTab(const EditorMovePaneTabIntent& intent,
                                   const EditorWorkspaceGeometry* geometry = nullptr)
        -> Result<void>;
    [[nodiscard]] auto ReleasePaneTab(const EditorReleasePaneTabIntent& intent) -> Result<void>;
    void CancelPaneTabGesture() noexcept;
    [[nodiscard]] auto SetContextDeckExpanded(const EditorSetContextDeckExpandedIntent& intent,
                                              const EditorWorkspaceGeometry& geometry)
        -> Result<void>;

    [[nodiscard]] auto CreatePersistenceSnapshot() const -> EditorWorkspacePersistenceSnapshot;
    [[nodiscard]] auto AcknowledgePersistenceWrite(std::uint64_t persistedRevision) -> Result<void>;

  private:
    struct PreparedPaneTabReorder {
        EditorWorkspaceAcceptedState candidate;
        std::size_t destinationIndex = 0;
    };

    struct PreparedPaneTabSplit {
        EditorWorkspaceAcceptedState candidate;
        SceneDockTarget target;
    };

    struct PreparedPaneTabInsert {
        EditorWorkspaceAcceptedState candidate;
        EditorWorkspaceNodeId destinationPaneGroup;
        std::size_t destinationIndex = 0;
    };

    using PreparedPaneTabAction =
        std::variant<PreparedPaneTabReorder, PreparedPaneTabInsert, PreparedPaneTabSplit>;

    struct PaneTabGesture {
        EditorPaneTabGestureFeedback feedback;
        EditorWorkspaceLogicalPoint pressPointer;
        float dragThreshold = 0.0F;
        std::uint64_t baseRevision = 0;
        std::optional<PreparedPaneTabAction> preparedAction;
    };

    struct PaneTabProposal {
        std::optional<std::size_t> destinationIndex;
        std::optional<EditorWorkspaceNodeId> destinationPaneGroup;
        std::vector<EditorWorkspaceDockTargetGeometry> dockTargets;
        std::optional<SceneDockTarget> highlightedTarget;
        std::optional<EditorWorkspaceDockPreviewGeometry> preview;
        std::optional<PreparedPaneTabAction> preparedAction;
    };

    [[nodiscard]] auto ResolvePaneTabProposal(const EditorMovePaneTabIntent& intent,
                                              const EditorWorkspaceGeometry* geometry,
                                              const PaneTabGesture& gesture) const
        -> Result<PaneTabProposal>;

    EditorWorkspaceSession(EditorWorkspaceAcceptedState accepted,
                           const FrozenEditorPaneRegistry& paneRegistry);

    [[nodiscard]] auto AcceptCandidate(EditorWorkspaceAcceptedState candidate) -> Result<void>;

    const FrozenEditorPaneRegistry* paneRegistry_ = nullptr;
    EditorWorkspaceAcceptedState accepted_;
    std::optional<PaneTabGesture> paneTabGesture_;
    std::uint64_t revision_ = 0;
    bool persistenceDirty_ = false;
};

} // namespace duct::editor
