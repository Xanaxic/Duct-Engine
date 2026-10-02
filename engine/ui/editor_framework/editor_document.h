#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/editor_document_id.h"
#include "engine/ui/editor_framework/editor_document_types.h"

#include <filesystem>
#include <optional>
#include <string_view>

namespace duct::editor_framework {

class CommandStack;
class ICommandContext;

/// Abstract interface for all editor documents (scenes, materials, blueprints…).
///
/// Each document owns its save path, dirty state, command stack, and command
/// context. Panels and tools interact with the document through this interface;
/// concrete product documents belong to their application owner. The current
/// SceneDocument lives in duct_editor_app; engine supplies its scene commands and context.
///
/// Lifetime: documents are owned by DocumentRegistry (unique_ptr<IDocument>).
/// All borrowed pointers from IDocument methods are valid only as long as the
/// owning registry is alive and holds the document.
class IDocument {
  public:
    virtual ~IDocument() = default;

    /// Stable persistent identity of this document (derived from AssetId or
    /// project-relative path, never a random GUID).
    [[nodiscard]] virtual auto Id() const noexcept -> DocumentId = 0;

    /// Document type (Scene, Material, …).
    [[nodiscard]] virtual auto Type() const noexcept -> DocumentType = 0;

    /// Human-readable display name (e.g. "Main.ductscene").
    [[nodiscard]] virtual auto DisplayName() const noexcept -> std::string_view = 0;

    /// Absolute file-system path to the source file, if the document has one.
    /// Returns nullopt for transient (unsaved) documents.
    [[nodiscard]] virtual auto SourcePath() const noexcept
        -> std::optional<std::filesystem::path> = 0;

    /// Write the document to disk.
    /// Returns Err if there is no project (no save target), on serialization
    /// failure, or on I/O failure. Never silently skips.
    [[nodiscard]] virtual auto Save() -> Result<void> = 0;

    /// True if the document has unsaved changes since the last save point.
    [[nodiscard]] virtual auto IsDirty() const noexcept -> bool = 0;

    /// The command stack for this document.
    /// Borrowed reference — valid for the document's lifetime.
    [[nodiscard]] virtual auto CommandStack() noexcept
        -> ::duct::editor_framework::CommandStack& = 0;

    /// The command context for this document type.
    /// Borrowed reference — valid for the document's lifetime.
    [[nodiscard]] virtual auto CommandContext() noexcept -> ICommandContext& = 0;
};

} // namespace duct::editor_framework
