#pragma once

#include "editor_workspace_accepted_state.h"
#include "editor_workspace_feedback.h"
#include "editor_workspace_geometry.h"
#include "editor_workspace_intent.h"

#include <cstdint>
#include <optional>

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
        return EditorWorkspaceFeedbackView(paneTabGestureFeedback_);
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
    struct PaneTabGesture {
        EditorWorkspaceLogicalPoint pressPointer;
        float dragThreshold = 0.0F;
        std::uint64_t baseRevision = 0;
    };

    struct PreparedPaneTabReorder {
        EditorWorkspaceAcceptedState candidate;
        std::size_t destinationIndex = 0;
        std::uint64_t baseRevision = 0;
    };

    struct PreparedPaneTabSplit {
        EditorWorkspaceAcceptedState candidate;
        SceneDockTarget target;
        EditorWorkspaceDockPreviewGeometry preview;
        std::uint64_t baseRevision = 0;
    };

    struct PreparedPaneTabInsert {
        EditorWorkspaceAcceptedState candidate;
        EditorWorkspaceNodeId destinationPaneGroup;
        std::size_t destinationIndex = 0;
        std::uint64_t baseRevision = 0;
    };

    EditorWorkspaceSession(EditorWorkspaceAcceptedState accepted,
                           const FrozenEditorPaneRegistry& paneRegistry);

    [[nodiscard]] auto AcceptCandidate(EditorWorkspaceAcceptedState candidate) -> Result<void>;

    const FrozenEditorPaneRegistry* paneRegistry_ = nullptr;
    EditorWorkspaceAcceptedState accepted_;
    std::optional<EditorPaneTabGestureFeedback> paneTabGestureFeedback_;
    std::optional<PaneTabGesture> paneTabGesture_;
    std::optional<PreparedPaneTabReorder> preparedPaneTabReorder_;
    std::optional<PreparedPaneTabSplit> preparedPaneTabSplit_;
    std::optional<PreparedPaneTabInsert> preparedPaneTabInsert_;
    std::uint64_t revision_ = 0;
    bool persistenceDirty_ = false;
};

} // namespace duct::editor
