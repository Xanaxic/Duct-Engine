#pragma once

// Editor command registry — process-local registration of top-level editor
// commands (file.save, edit.undo, etc.) by stable string name + interned
// handle.
//
// Identity model: same as EditorPanelRegistry — stable string name is the
// contract, EditorCommandId is a process-local interned handle, never
// persisted.
//
// Naming distinction (spec §11.0): EditorCommandInvokeContext is the
// "command invocation context" given to command handlers (holds services /
// selection / active document). This is DIFFERENT from IEditorCommandContext
// (the document mutation context given to IEditorCommand::Apply/Revert). Do
// not mix them — the command registry deals with handlers + invoke context;
// the command stack deals with IEditorCommand + IEditorCommandContext.

#include "engine/core/error/result.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace duct::editor_framework {

struct EditorServices;

/// Process-local interned handle for commands.
struct EditorCommandId {
    std::uint64_t value = 0;
    [[nodiscard]] auto IsValid() const noexcept -> bool { return value != 0; }
    bool operator==(const EditorCommandId&) const = default;
};

struct EditorCommandDesc {
    std::string_view stableName;         // "duct.file.save"
    std::string_view displayName;        // "Save"
    std::string_view defaultActionName;  // "duct.action.save" (PR 7b resolves)
};

/// Command invocation context — passed to IEditorCommandHandler::Execute.
/// Holds borrowed services + active document state for the current invocation.
/// Runtime service bag, not a persistent contract; fields are filled as PRs
/// land (PR 5: services; PR 6c: active document; PR 7b: input state).
struct EditorCommandInvokeContext {
    EditorServices* services = nullptr;
    // PR 6c: EditorDocument* activeDocument = nullptr;
    // PR 7b: EditorInputSystem* input = nullptr;
};

/// Command handler interface. A handler is the top-level "what happens when
/// this command fires" logic (e.g. file.save -> take active document -> Save).
/// It does NOT directly mutate document data — that goes through the command
/// stack (IEditorCommand + IEditorCommandContext).
class IEditorCommandHandler {
  public:
    virtual ~IEditorCommandHandler() = default;
    [[nodiscard]] virtual auto Execute(EditorCommandInvokeContext& ctx) -> Result<void> = 0;
};

class EditorCommandRegistry {
  public:
    EditorCommandRegistry();  // defined in .cpp (Impl incomplete here)
    ~EditorCommandRegistry();

    EditorCommandRegistry(const EditorCommandRegistry&) = delete;
    auto operator=(const EditorCommandRegistry&) -> EditorCommandRegistry& = delete;
    EditorCommandRegistry(EditorCommandRegistry&&) noexcept;  // defined in .cpp (Impl incomplete here)
    auto operator=(EditorCommandRegistry&&) noexcept -> EditorCommandRegistry&;  // defined in .cpp

    /// Register a command + handler. Duplicate stableName returns Err.
    [[nodiscard]] auto Register(EditorCommandDesc desc,
                                std::unique_ptr<IEditorCommandHandler> handler)
        -> Result<EditorCommandId>;

    /// Resolve a stable name to its handle. Unknown name returns Err.
    [[nodiscard]] auto Find(std::string_view stableName) const -> Result<EditorCommandId>;

    /// Execute a registered command by handle.
    [[nodiscard]] auto Execute(EditorCommandId id, EditorCommandInvokeContext& ctx)
        -> Result<void>;

    /// Look up a command's desc by handle. Invalid handle returns nullptr.
    [[nodiscard]] auto Get(EditorCommandId id) const noexcept -> const EditorCommandDesc*;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor_framework
