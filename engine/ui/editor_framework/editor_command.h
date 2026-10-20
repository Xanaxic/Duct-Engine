#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/editor_command_context.h"

#include <string_view>

namespace duct::editor_framework {

/// Generic editor command decoupled from any concrete document type.
///
/// Commands receive an ICommandContext& at apply / revert time and
/// downcast it to the concrete context they expect (e.g. SceneCommandContext).
/// This lets the same command-stack mechanism work across Scene, Material,
/// Blueprint, Graph, and Timeline documents.
class ICommand {
  public:
    virtual ~ICommand() = default;

    virtual auto Apply(ICommandContext& ctx) -> Result<void> = 0;
    virtual auto Revert(ICommandContext& ctx) -> Result<void> = 0;
    virtual auto MergeWith(const ICommand& other) -> bool {
        (void)other;
        return false;
    }
    // Derived-result association still dirties the document but does not change source inputs.
    [[nodiscard]] virtual auto ChangesSourceInputs() const noexcept -> bool { return true; }
    [[nodiscard]] virtual auto Label() const -> std::string_view = 0;
};

} // namespace duct::editor_framework
