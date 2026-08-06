#pragma once

#include "editor_workspace_drag_transaction.h"
#include "editor_workspace_model.h"
#include "engine/core/error/result.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace duct::editor {

struct EditorWorkspaceDragPayload {
    EditorWorkspaceInstanceId workspace;
    EditorWorkspaceHostId sourceHost;

    friend constexpr auto operator==(const EditorWorkspaceDragPayload&,
                                     const EditorWorkspaceDragPayload&) noexcept -> bool = default;
};

enum class EditorWorkspaceDragSessionState : std::uint8_t {
    Idle,
    Dragging,
    AwaitingTargetHostCreation,
};

struct EditorWorkspaceRuntimeMutation {
    std::vector<EditorWorkspaceHostEffect> effects{};
};

class EditorWorkspaceRuntime final {
  public:
    [[nodiscard]] static auto Create(EditorWorkspaceRuntimeState initialState)
        -> Result<EditorWorkspaceRuntime>;

    EditorWorkspaceRuntime(const EditorWorkspaceRuntime&) = delete;
    auto operator=(const EditorWorkspaceRuntime&) -> EditorWorkspaceRuntime& = delete;
    EditorWorkspaceRuntime(EditorWorkspaceRuntime&&) noexcept = default;
    auto operator=(EditorWorkspaceRuntime&&) noexcept -> EditorWorkspaceRuntime& = default;

    [[nodiscard]] auto State() const noexcept -> const EditorWorkspaceRuntimeState& {
        return state_;
    }
    [[nodiscard]] auto DragState() const noexcept -> EditorWorkspaceDragSessionState {
        return dragState_;
    }
    [[nodiscard]] auto DragPayload() const noexcept
        -> const std::optional<EditorWorkspaceDragPayload>& {
        return dragPayload_;
    }

    [[nodiscard]] auto Activate(EditorWorkspaceHostId host, EditorWorkspaceInstanceId workspace)
        -> Result<EditorWorkspaceRuntimeMutation>;

    [[nodiscard]] auto BeginDrag(EditorWorkspaceDragPayload payload) -> Result<void>;
    [[nodiscard]] auto DropOnExistingHost(EditorWorkspaceHostId targetHost, std::size_t targetIndex)
        -> Result<EditorWorkspaceRuntimeMutation>;
    [[nodiscard]] auto PrepareNewHost(EditorWorkspaceHostState newHost, std::size_t targetIndex = 0)
        -> Result<EditorWorkspaceRuntimeMutation>;
    [[nodiscard]] auto ConfirmPreparedHostCreated() -> Result<EditorWorkspaceRuntimeMutation>;
    [[nodiscard]] auto RejectPreparedHostCreation() -> Result<void>;
    [[nodiscard]] auto AbortPreparedHostAfterCreation() -> Result<EditorWorkspaceRuntimeMutation>;
    [[nodiscard]] auto CancelDrag() -> Result<void>;

    [[nodiscard]] auto CloseAuxiliaryHost(EditorWorkspaceHostId host)
        -> Result<EditorWorkspaceRuntimeMutation>;
    [[nodiscard]] auto ReturnWorkspaceToPrimary(EditorWorkspaceInstanceId workspace)
        -> Result<EditorWorkspaceRuntimeMutation>;
    [[nodiscard]] auto ReturnAllWorkspacesToPrimary() -> Result<EditorWorkspaceRuntimeMutation>;
    [[nodiscard]] auto
    RestoreWorkspacesToPrimary(std::span<const EditorWorkspaceInstanceId> orderedWorkspaces)
        -> Result<EditorWorkspaceRuntimeMutation>;

  private:
    explicit EditorWorkspaceRuntime(EditorWorkspaceRuntimeState initialState)
        : state_(std::move(initialState)) {}

    void ResetDrag() noexcept;

    EditorWorkspaceRuntimeState state_{};
    EditorWorkspaceDragSessionState dragState_ = EditorWorkspaceDragSessionState::Idle;
    std::optional<EditorWorkspaceDragPayload> dragPayload_{};
    std::optional<EditorWorkspaceHostState> preparedHost_{};
    std::optional<std::size_t> preparedTargetIndex_{};
    EditorWorkspaceMoveTransaction transaction_{};
};

} // namespace duct::editor
