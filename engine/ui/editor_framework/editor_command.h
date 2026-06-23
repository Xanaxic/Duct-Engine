#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/editor_command_context.h"

#include <string_view>

namespace duct::editor_framework {

/// Generic editor command decoupled from any concrete document type.
///
/// Commands receive an IEditorCommandContext& at apply / revert time and
/// downcast it to the concrete context they expect (e.g. SceneCommandContext).
/// This lets the same command-stack mechanism work across Scene, Material,
/// Blueprint, Graph, and Timeline documents.
class IEditorCommand {
  public:
    virtual ~IEditorCommand() = default;

    virtual auto Apply(IEditorCommandContext& ctx) -> Result<void> = 0;
    virtual auto Revert(IEditorCommandContext& ctx) -> Result<void> = 0;
    virtual auto MergeWith(const IEditorCommand& other) -> bool {
        (void)other;
        return false;
    }
    [[nodiscard]] virtual auto Label() const -> std::string_view = 0;
};

} // namespace duct::editor_framework
