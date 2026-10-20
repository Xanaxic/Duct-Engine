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
    // Undo retention is capped by a step count, not bytes: ICommand exposes no
    // deep-size hook by design, and each entry owns its whole payload, so
    // dropping an entry releases its memory. The cap bounds the number of
    // entries kept in the stack (applied entries plus the in-stack redo
    // branch; an active merge gesture parks its redo branch outside the
    // stack). Once the cap is exceeded, the oldest applied entries are
    // discarded and their states are no longer undoable. A limit of 0 disables
    // the cap.
    static constexpr std::size_t kDefaultHistoryLimit = 256;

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

    // Monotonic author-write boundary, independent of undo depth/save points. An entered
    // Apply/Revert may leave changes on failure, so its sequence is never rolled back.
    // Selection, viewport navigation and history bookkeeping do not enter this boundary.
    [[nodiscard]] auto EditSequence() const noexcept -> std::uint64_t { return editSequence_; }

    [[nodiscard]] auto SourceEditSequence() const noexcept -> std::uint64_t {
        return sourceEditSequence_;
    }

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

    /// Caps the retained history and immediately discards the oldest applied
    /// entries beyond the new cap. The cap is also enforced when history grows
    /// (Execute, CommitMergeGesture). An active merge gesture may keep its own
    /// entries above the cap because CancelMergeGesture must still be able to
    /// revert them; later executions discard them once the gesture ends. 0
    /// disables the cap.
    void SetHistoryLimit(std::size_t limit);
    [[nodiscard]] auto GetHistoryLimit() const noexcept -> std::size_t;

  private:
    friend class Transaction;
    void RecordPreviewEdit() noexcept {
        ++editSequence_;
        ++sourceEditSequence_;
    }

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

    // Discards the oldest applied entries while commands_.size() exceeds
    // historyLimit_. Redo entries (past cursor_) and entries owned by an active
    // merge gesture (past startCursor) are never dropped, so redo and
    // CancelMergeGesture keep operating on the same states; cursor_ and
    // savePoint_ are shifted to match what remains.
    void TrimToHistoryLimit();

    std::vector<Entry> commands_{};
    std::size_t cursor_ = 0;
    std::uint64_t editSequence_ = 0;
    std::uint64_t sourceEditSequence_ = 0;
    std::size_t historyLimit_ = kDefaultHistoryLimit;
    std::optional<std::size_t> savePoint_ = std::size_t{0};
    std::optional<ActiveMergeGesture> activeMergeGesture_{};
};

} // namespace duct::editor_framework
