#pragma once

#include "engine/ui/editor_framework/editor_command.h"
#include "engine/ui/editor_framework/editor_command_context.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace duct::editor_framework {

struct EditorCommandMergeKey {
    // 0 means the command is a discrete edit and must never merge implicitly.
    // Callers that own an active drag/transaction supply a stable non-zero id.
    std::uint64_t gestureId = 0;

    [[nodiscard]] auto IsActive() const noexcept -> bool { return gestureId != 0; }
};

class EditorCommandStack {
  public:
    // A merge gesture is an explicit edit boundary for continuously updated
    // controls. Update commands carrying the same key merge into one undo item.
    // Cancel reverts applied merge commands on the success path and restores
    // the redo branch and save point that existed at Begin. If a Revert fails,
    // the merge is still released, history is not rewritten as a successful
    // cancel, save point is cleared, and the document stays dirty.
    auto BeginMergeGesture(EditorCommandMergeKey mergeKey) -> Result<void>;
    auto CommitMergeGesture(EditorCommandMergeKey mergeKey) -> Result<void>;
    auto CancelMergeGesture(EditorCommandMergeKey mergeKey, IEditorCommandContext& ctx)
        -> Result<void>;
    [[nodiscard]] auto IsMergeGestureActive() const noexcept -> bool;

    auto Execute(std::unique_ptr<IEditorCommand> command, IEditorCommandContext& ctx)
        -> Result<void>;
    auto Execute(std::unique_ptr<IEditorCommand> command, IEditorCommandContext& ctx,
                 EditorCommandMergeKey mergeKey) -> Result<void>;
    auto Undo(IEditorCommandContext& ctx) -> Result<void>;
    auto Redo(IEditorCommandContext& ctx) -> Result<void>;

    [[nodiscard]] auto CanUndo() const noexcept -> bool;
    [[nodiscard]] auto CanRedo() const noexcept -> bool;
    void MarkSavePoint();
    [[nodiscard]] auto IsDirty() const noexcept -> bool;

  private:
    struct Entry {
        std::unique_ptr<IEditorCommand> command{};
        EditorCommandMergeKey mergeKey{};
    };

    struct ActiveMergeGesture {
        EditorCommandMergeKey key{};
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
