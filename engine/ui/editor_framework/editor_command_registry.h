#pragma once

// Editor command registry — process-local registration of top-level editor
// commands (file.save, edit.undo, etc.) by stable string name + interned
// handle.
//
// Identity model: the stable string name is the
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
#include <optional>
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
    std::string_view stableName;        // "duct.file.save"
    std::string_view displayName;       // "Save"
    std::string_view defaultActionName; // "duct.action.save"
};

/// Command invocation context — passed to IEditorCommandHandler availability and execution.
/// Holds borrowed services + active document state for the current invocation.
/// Runtime service bag, not a persistent contract.
struct EditorCommandInvokeContext {
    EditorServices* services = nullptr;
};

/// Command handler interface. A handler is the top-level "what happens when
/// this command fires" logic (e.g. file.save -> take active document -> Save).
/// It does NOT directly mutate document data — that goes through the command
/// stack (IEditorCommand + IEditorCommandContext).
class IEditorCommandHandler {
  public:
    virtual ~IEditorCommandHandler() = default;
    [[nodiscard]] virtual auto CanExecute(const EditorCommandInvokeContext& ctx) const
        -> Result<bool> = 0;
    [[nodiscard]] virtual auto Execute(EditorCommandInvokeContext& ctx) -> Result<void> = 0;
};

class EditorCommandRegistry {
  public:
    EditorCommandRegistry(); // defined in .cpp (Impl incomplete here)
    ~EditorCommandRegistry();

    EditorCommandRegistry(const EditorCommandRegistry&) = delete;
    auto operator=(const EditorCommandRegistry&) -> EditorCommandRegistry& = delete;
    EditorCommandRegistry(
        EditorCommandRegistry&&) noexcept; // defined in .cpp (Impl incomplete here)
    auto operator=(EditorCommandRegistry&&) noexcept -> EditorCommandRegistry&; // defined in .cpp

    /// Register a command + handler. Duplicate stableName or non-empty defaultActionName
    /// returns Err.
    [[nodiscard]] auto Register(EditorCommandDesc desc,
                                std::unique_ptr<IEditorCommandHandler> handler)
        -> Result<EditorCommandId>;

    /// Resolve a stable name to its handle. Unknown name returns Err.
    [[nodiscard]] auto Find(std::string_view stableName) const -> Result<EditorCommandId>;

    /// Resolve the single command associated with a registered action. A missing mapping is
    /// normal control flow; duplicate non-empty mappings are rejected during Register().
    [[nodiscard]] auto FindByDefaultActionName(std::string_view actionName) const
        -> Result<std::optional<EditorCommandId>>;

    /// Query whether a registered command is currently executable.
    [[nodiscard]] auto CanExecute(EditorCommandId id, const EditorCommandInvokeContext& ctx) const
        -> Result<bool>;

    /// Execute a registered command by handle.
    [[nodiscard]] auto Execute(EditorCommandId id, EditorCommandInvokeContext& ctx) -> Result<void>;

    /// Look up a command's desc by handle. Invalid handle returns nullptr.
    [[nodiscard]] auto Get(EditorCommandId id) const noexcept -> const EditorCommandDesc*;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor_framework
