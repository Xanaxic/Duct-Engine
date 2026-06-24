#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/editor_document.h"
#include "engine/ui/editor_framework/editor_document_types.h"

#include <cstdint>
#include <memory>

namespace duct::editor_framework {

/// Process-local interned instance handle for a document held by the registry.
/// This is NOT the persistent identity — use EditorDocumentId for that.
/// The handle is valid only within a single process run and must not be serialized.
struct EditorDocumentInstanceId {
    std::uint64_t value = 0;
    [[nodiscard]] auto IsValid() const noexcept -> bool { return value != 0; }
    bool operator==(const EditorDocumentInstanceId&) const = default;
};

/// Registry of editor documents (scenes, materials, blueprints, …).
///
/// Owns all registered IEditorDocument instances (via unique_ptr).
/// In E6 there is exactly one active document (the default SceneDocument).
/// The registry is the preparation for multi-document support in future batches.
///
/// Identity contract:
///   - The registry deduplicates by EditorDocumentId. Attempting to register a
///     second document with the same EditorDocumentId returns Err (no silent
///     overwrite).
///   - The interned handle (EditorDocumentInstanceId) is a process-local,
///     non-serialized fast reference.
///   - Persistent restore uses EditorDocumentId (AssetId / source path).
///
/// Layer: duct_editor_framework (interface + mechanism).
/// Concrete document impls (SceneDocument) live in duct_editor_documents.
class EditorDocumentRegistry {
public:
    EditorDocumentRegistry();
    ~EditorDocumentRegistry();

    EditorDocumentRegistry(const EditorDocumentRegistry&) = delete;
    auto operator=(const EditorDocumentRegistry&) -> EditorDocumentRegistry& = delete;
    EditorDocumentRegistry(EditorDocumentRegistry&&) noexcept;
    auto operator=(EditorDocumentRegistry&&) noexcept -> EditorDocumentRegistry&;

    // -------------------------------------------------------------------------
    // Registration
    // -------------------------------------------------------------------------

    /// Register a document instance. Returns a process-local handle.
    /// Duplicate EditorDocumentId returns Err — no silent overwrite.
    /// The registry takes ownership via unique_ptr.
    [[nodiscard]] auto Register(std::unique_ptr<IEditorDocument> doc)
        -> Result<EditorDocumentInstanceId>;

    // -------------------------------------------------------------------------
    // Lookup
    // -------------------------------------------------------------------------

    /// Find the instance handle for a persistent document identity.
    /// Returns Err if not found.
    [[nodiscard]] auto Find(const EditorDocumentId& id) const
        -> Result<EditorDocumentInstanceId>;

    /// Get a borrowed pointer to a document by instance handle.
    /// Returns Err if the handle is invalid or not registered.
    [[nodiscard]] auto Get(EditorDocumentInstanceId id) const -> Result<IEditorDocument*>;

    // -------------------------------------------------------------------------
    // Active document (E6: exactly one; future: active set)
    // -------------------------------------------------------------------------

    /// The currently active document handle. Invalid handle means none active.
    [[nodiscard]] auto ActiveDocument() const noexcept -> EditorDocumentInstanceId;

    /// Set the active document by handle. Pass an invalid handle to clear.
    void SetActiveDocument(EditorDocumentInstanceId id) noexcept;

    /// Convenience: get the active document as a borrowed pointer.
    /// Returns nullptr if no active document is set.
    [[nodiscard]] auto GetActiveDocument() const noexcept -> IEditorDocument*;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor_framework
