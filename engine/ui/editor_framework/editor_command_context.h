#pragma once

#include "engine/ui/editor_framework/editor_document_types.h"

namespace duct::editor_framework {

/// Base class for document-scoped command contexts.
///
/// Each document type (Scene, Material, Blueprint, …) provides its own context
/// subclass that holds the document state needed by commands.  Commands receive
/// the context through ICommand::Apply / Revert and downcast to the
/// concrete type they expect.
class ICommandContext {
  public:
    virtual ~ICommandContext() = default;

    [[nodiscard]] virtual auto DocumentType() const noexcept
        -> ::duct::editor_framework::DocumentType = 0;
};

} // namespace duct::editor_framework
