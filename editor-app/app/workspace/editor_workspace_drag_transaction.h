#pragma once

#include "editor_workspace_host_reducer.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace duct::editor {

enum class EditorWorkspaceMoveTransactionState : std::uint8_t {
    Idle,
    Dragging,
    TargetPrepared,
    Committed,
    Canceled,
    Failed,
};

class EditorWorkspaceMoveTransaction final {
  public:
    [[nodiscard]] auto Begin(EditorWorkspaceMoveRequest request) -> Result<void>;
    [[nodiscard]] auto PrepareTarget(const EditorWorkspaceRuntimeState& state)
        -> Result<std::vector<EditorWorkspaceHostEffect>>;
    [[nodiscard]] auto ConfirmTargetPrepared(const EditorWorkspaceRuntimeState& state)
        -> Result<void>;
    [[nodiscard]] auto Commit(const EditorWorkspaceRuntimeState& state)
        -> Result<EditorWorkspaceHostReduction>;
    [[nodiscard]] auto Cancel() -> Result<void>;
    [[nodiscard]] auto MarkFailed() -> Result<void>;

    [[nodiscard]] auto State() const noexcept -> EditorWorkspaceMoveTransactionState {
        return state_;
    }

  private:
    EditorWorkspaceMoveTransactionState state_ = EditorWorkspaceMoveTransactionState::Idle;
    std::optional<EditorWorkspaceMoveRequest> request_;
    bool targetCreationRequested_ = false;
};

} // namespace duct::editor
