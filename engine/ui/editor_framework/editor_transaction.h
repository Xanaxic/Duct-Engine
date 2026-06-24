#pragma once

// EditorTransaction (PR 9 — batch-e6-pr9) — document-scoped preview/commit/cancel.
//
// Spec §4.1 / §11.2:
//   Begin(document, desc)          — bind to a document, enter active state.
//   Preview(unique_ptr<mutation>)  — apply a preview value each drag frame;
//                                    auto-reverts the previous preview first.
//   Commit(unique_ptr<command>)    — revert preview, then execute/push command.
//   Cancel()                       — revert preview, do NOT push command.
//
// Gizmo drag = one undo command (§9.4):
//   - Begin once when drag starts.
//   - Preview each drag frame (reverts+applies each time).
//   - Commit once on mouse-up.
//   - Cancel on Escape / document close.
//
// Document close rule: the owner (EditorHost / document) MUST call Cancel()
// before destroying a document that holds an active transaction.
//
// Ownership rule (unique_ptr):
//   Transaction owns the last preview mutation.  Avoids borrowed-pointer
//   lifetime hazards on stack temporaries.

#include "engine/core/error/result.h"

#include <memory>
#include <string_view>

namespace duct::editor_framework {

class IEditorDocument;
class IEditorCommand;

struct EditorTransactionDesc {
    std::string_view label; // e.g. "Transform Entity"  (undo stack display + diagnostic)
};

/// Interface for a preview mutation applied during a drag gesture.
///
/// Each drag frame the tool creates a new IEditorPreviewMutation and passes it
/// to EditorTransaction::Preview.  The transaction owns the previous mutation;
/// it calls Revert() before replacing it.
///
/// Implementations:
///   Apply()  — write the preview value into ECS and mark transform dirty.
///   Revert() — undo the preview write, restore prior value, mark dirty.
///
/// Both methods are Result<void> so the transaction can surface ECS errors.
class IEditorPreviewMutation {
public:
    virtual ~IEditorPreviewMutation() = default;

    [[nodiscard]] virtual auto Apply()  -> Result<void> = 0;
    [[nodiscard]] virtual auto Revert() -> Result<void> = 0;
};

class EditorTransaction {
public:
    EditorTransaction() = default;
    ~EditorTransaction() = default;

    EditorTransaction(const EditorTransaction&) = delete;
    auto operator=(const EditorTransaction&) -> EditorTransaction& = delete;
    EditorTransaction(EditorTransaction&&) = default;
    auto operator=(EditorTransaction&&) -> EditorTransaction& = default;

    // ---- Session control ------------------------------------------------

    /// Start a transaction bound to the given document.
    /// Fails if a transaction is already active — callers must Cancel() first.
    [[nodiscard]] auto Begin(IEditorDocument& document, EditorTransactionDesc desc)
        -> Result<void>;

    /// Apply a preview mutation for this drag frame.
    ///
    /// Automatically reverts the previous owned mutation before applying the new
    /// one.  Fails if no transaction is active.  Ownership of mutation transfers
    /// to the transaction.
    [[nodiscard]] auto Preview(std::unique_ptr<IEditorPreviewMutation> mutation) -> Result<void>;

    /// Commit the transaction: revert preview, then execute command on the bound
    /// document's CommandStack.  Exits active state.
    ///
    /// For absolute-value commands (SetTransformCommand): Revert restores the
    /// before-state; command.Apply sets the after-state — idempotent, no
    /// double-increment.
    [[nodiscard]] auto Commit(std::unique_ptr<IEditorCommand> command) -> Result<void>;

    /// Cancel the transaction: revert preview, do NOT push command.
    /// Exits active state.
    [[nodiscard]] auto Cancel() -> Result<void>;

    // ---- State query -------------------------------------------------------

    [[nodiscard]] bool IsActive() const noexcept { return active_; }

private:
    IEditorDocument*                      document_  = nullptr;
    std::unique_ptr<IEditorPreviewMutation> preview_  = nullptr;
    bool                                   active_   = false;
};

} // namespace duct::editor_framework
