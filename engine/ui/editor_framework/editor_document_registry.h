#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/editor_document.h"
#include "engine/ui/editor_framework/editor_document_types.h"

#include <cstdint>
#include <memory>
#include <vector>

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
/// The current EditorWorkbench uses one active document at a time; the registry
/// keeps the document lifetime and identity contract separate from workbench policy.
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

    /// Refresh the lookup key after an owned document intentionally changes
    /// its persistent identity, such as a transient document becoming a
    /// project-relative file after SaveAs. The previous id must be supplied so
    /// stale index state cannot be silently abandoned.
    [[nodiscard]] auto RefreshDocumentIdentity(EditorDocumentInstanceId id,
                                               const EditorDocumentId& previousId) -> Result<void>;

    /// Replace the document owned by an existing instance handle while keeping
    /// the handle stable. Used by single-document Open flows that swap the
    /// active document contents and identity instead of opening a new tab.
    [[nodiscard]] auto CanReplaceDocument(EditorDocumentInstanceId id,
                                          const IEditorDocument& doc) const -> Result<void>;

    [[nodiscard]] auto ReplaceDocument(EditorDocumentInstanceId id,
                                       std::unique_ptr<IEditorDocument> doc) -> Result<void>;

    /// Remove an owned document by process-local handle. The document identity
    /// index is removed atomically; if the removed document was active, the
    /// active handle is cleared. Other handles remain stable.
    [[nodiscard]] auto Unregister(EditorDocumentInstanceId id) -> Result<void>;

    // -------------------------------------------------------------------------
    // Lookup
    // -------------------------------------------------------------------------

    /// Find the instance handle for a persistent document identity.
    /// Returns Err if not found.
    [[nodiscard]] auto Find(const EditorDocumentId& id) const -> Result<EditorDocumentInstanceId>;

    /// Get a borrowed pointer to a document by instance handle.
    /// Returns Err if the handle is invalid or not registered.
    [[nodiscard]] auto Get(EditorDocumentInstanceId id) const -> Result<IEditorDocument*>;

    /// Snapshot the currently registered document handles. The registry owns
    /// document lifetimes; callers must revalidate a handle with Get() before
    /// use if they keep the snapshot across mutations.
    [[nodiscard]] auto DocumentHandles() const -> std::vector<EditorDocumentInstanceId>;

    [[nodiscard]] auto DocumentCount() const noexcept -> std::size_t;

    // -------------------------------------------------------------------------
    // Active document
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
