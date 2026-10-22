#pragma once

// Editor command registry — process-local registration of top-level editor
// commands (file.save, edit.undo, etc.) by stable string name + interned
// handle.
//
// Identity model: the stable string name is the
// contract, CommandId is a process-local interned handle, never
// persisted.
//
// Naming distinction (spec §11.0): CommandInvokeContext is the
// "command invocation context" given to command handlers (holds services /
// selection / active document). This is DIFFERENT from ICommandContext
// (the document mutation context given to ICommand::Apply/Revert). Do
// not mix them — the command registry deals with handlers + invoke context;
// the command stack deals with ICommand + ICommandContext.

#include "engine/core/error/result.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace duct::editor_framework {

struct Services;

/// Process-local interned handle for commands.
struct CommandId {
    std::uint64_t value = 0;
    [[nodiscard]] auto IsValid() const noexcept -> bool { return value != 0; }
    bool operator==(const CommandId&) const = default;
};

struct CommandDesc {
    std::string_view stableName;          // "duct.file.save"
    std::string_view displayName;         // "Save"
    std::string_view defaultActionName{}; // "duct.action.save"
};

/// Command invocation context — passed to ICommandHandler availability and execution.
/// Holds borrowed services + active document state for the current invocation.
/// Runtime service bag, not a persistent contract.
struct CommandInvokeContext {
    Services* services = nullptr;
};

struct CommandAvailability {
    bool executable = false;
    // Owns dynamic reasons (for example, conflicting scene entity names) across projection.
    std::string reason{};
};

/// Command handler interface. A handler is the top-level "what happens when
/// this command fires" logic (e.g. file.save -> take active document -> Save).
/// It does NOT directly mutate document data — that goes through the command
/// stack (ICommand + ICommandContext).
class ICommandHandler {
  public:
    virtual ~ICommandHandler() = default;
    [[nodiscard]] virtual auto CanExecute(const CommandInvokeContext& ctx) const
        -> Result<CommandAvailability> = 0;
    [[nodiscard]] virtual auto Execute(CommandInvokeContext& ctx) -> Result<void> = 0;
};

class CommandRegistry {
  public:
    CommandRegistry(); // defined in .cpp (Impl incomplete here)
    ~CommandRegistry();

    CommandRegistry(const CommandRegistry&) = delete;
    auto operator=(const CommandRegistry&) -> CommandRegistry& = delete;
    CommandRegistry(CommandRegistry&&) noexcept; // defined in .cpp (Impl incomplete here)
    auto operator=(CommandRegistry&&) noexcept -> CommandRegistry&; // defined in .cpp

    /// Register a command + handler. Duplicate stableName or non-empty defaultActionName
    /// returns Err.
    [[nodiscard]] auto Register(CommandDesc desc, std::unique_ptr<ICommandHandler> handler)
        -> Result<CommandId>;

    /// Resolve a stable name to its handle. Unknown name returns Err.
    [[nodiscard]] auto Find(std::string_view stableName) const -> Result<CommandId>;

    /// Resolve the single command associated with a registered action. A missing mapping is
    /// normal control flow; duplicate non-empty mappings are rejected during Register().
    [[nodiscard]] auto FindByDefaultActionName(std::string_view actionName) const
        -> Result<std::optional<CommandId>>;

    /// Query whether a registered command is currently executable.
    [[nodiscard]] auto CanExecute(CommandId id, const CommandInvokeContext& ctx) const
        -> Result<CommandAvailability>;

    /// Execute a registered command by handle.
    [[nodiscard]] auto Execute(CommandId id, CommandInvokeContext& ctx) -> Result<void>;

    /// Look up a command's desc by handle. Invalid handle returns nullptr.
    [[nodiscard]] auto Get(CommandId id) const noexcept -> const CommandDesc*;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor_framework
