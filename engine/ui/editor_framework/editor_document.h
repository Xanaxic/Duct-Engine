#pragma once

#include "engine/ui/editor_framework/editor_document_types.h"

#include <string_view>

namespace duct::editor_framework {

class EditorCommandStack;
class IEditorCommandContext;

/// Abstract editor document.
///
/// Full interface (dirty tracking, save, command context) is landed by PR 6c.
/// This minimal shell exists so that headers split by dependency order
/// (editor_document.h depends on editor_command_stack.h for the command-stack
/// member, but IEditorCommandContext only needs EditorDocumentType) can be
/// written without circular includes.
class IEditorDocument {
public:
    virtual ~IEditorDocument() = default;

    [[nodiscard]] virtual auto Type() const noexcept -> EditorDocumentType = 0;
    [[nodiscard]] virtual auto DisplayName() const -> std::string_view = 0;
};

} // namespace duct::editor_framework
