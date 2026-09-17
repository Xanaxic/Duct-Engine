#pragma once

#include "engine/ui/editor_framework/editor_command.h"
#include "engine/ui/editor_framework/editor_command_context.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace duct::editor_framework {

struct CommandMergeKey {
    // 0 means the command is a discrete edit and must never merge implicitly.
    // Callers that own an active drag/transaction supply a stable non-zero id.
    std::uint64_t gestureId = 0;

    [[nodiscard]] auto IsActive() const noexcept -> bool { return gestureId != 0; }
};

class CommandStack {
  public:
    // A merge gesture is an explicit edit boundary for continuously updated
    // controls. Update commands carrying the same key merge into one undo item.
    // Cancel reverts applied merge commands on the success path and restores
    // the redo branch and save point that existed at Begin. If a Revert fails,
    // the merge is still released, history is not rewritten as a successful
    // cancel, save point is cleared, and the document stays dirty.
    auto BeginMergeGesture(CommandMergeKey mergeKey) -> Result<void>;
    auto CommitMergeGesture(CommandMergeKey mergeKey) -> Result<void>;
    auto CancelMergeGesture(CommandMergeKey mergeKey, ICommandContext& ctx) -> Result<void>;
    [[nodiscard]] auto IsMergeGestureActive() const noexcept -> bool;

    auto Execute(std::unique_ptr<ICommand> command, ICommandContext& ctx) -> Result<void>;
    auto Execute(std::unique_ptr<ICommand> command, ICommandContext& ctx, CommandMergeKey mergeKey)
        -> Result<void>;
    auto Undo(ICommandContext& ctx) -> Result<void>;
    auto Redo(ICommandContext& ctx) -> Result<void>;

    [[nodiscard]] auto CanUndo() const noexcept -> bool;
    [[nodiscard]] auto CanRedo() const noexcept -> bool;
    void MarkSavePoint();
    [[nodiscard]] auto IsDirty() const noexcept -> bool;

    // Read-only counts for memory observation. These are O(1) reads of the
    // stack's own state and expose entry counts only; there is no ICommand
    // deep-size interface. CommandStack is single-thread-owned (no internal
    // synchronization), so call these on the thread that owns the stack.

    /// Entries in the applied branch. An active merge gesture parks the redo
    /// branch in displacedRedo, so those entries are not counted here.
    [[nodiscard]] auto GetHistoryCount() const noexcept -> std::size_t;
    /// Applied entries before the redo branch; equals the undo depth.
    [[nodiscard]] auto GetUndoCursor() const noexcept -> std::size_t;
    /// Entries after the cursor in the applied branch. During an active merge
    /// gesture the parked redo branch is reported by GetMergeDisplacedRedoCount.
    [[nodiscard]] auto GetRedoCount() const noexcept -> std::size_t;
    /// Redo entries parked by an active merge gesture; zero when none is active.
    [[nodiscard]] auto GetMergeDisplacedRedoCount() const noexcept -> std::size_t;

  private:
    struct Entry {
        std::unique_ptr<ICommand> command{};
        CommandMergeKey mergeKey{};
    };

    struct ActiveMergeGesture {
        CommandMergeKey key{};
        std::size_t startCursor = 0;
        std::optional<std::size_t> originalSavePoint{};
        std::vector<Entry> displacedRedo{};
    };

    std::vector<Entry> commands_{};
    std::size_t cursor_ = 0;
    std::optional<std::size_t> savePoint_ = std::size_t{0};
    std::optional<ActiveMergeGesture> activeMergeGesture_{};
};

} // namespace duct::editor_framework
