#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_documents/scene_command_context.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_document.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <string>

namespace duct::core {
class TypeRegistry;
} // namespace duct::core

namespace duct::scene {
class SceneSerializer;
class SceneWorld;
} // namespace duct::scene

namespace duct::editor_documents {

/// SceneDocument v0 — wraps the project default scene.
///
/// Owns:
///   - The EditorDocumentId (form B: project-relative source path).
///   - A SceneCommandContext (borrowed SceneWorld reference).
///   - A borrowed reference to SceneSerializer and SceneWorld (both provided
///     at construction and must outlive the document).
///   - A borrowed reference to an EditorCommandStack (the EditContext's command
///     stack — see spec §5 note "or exposes current EditContext command stack").
///     This avoids duplicating the command stack when the Host already owns one.
///
/// Save() writes to the project-relative content path using the atomic-replace
/// helper. It fails explicitly when no save path is available.
///
/// IsDirty() reflects whether the command stack is dirty OR requiresInitialSave.
class SceneDocument final : public editor_framework::IEditorDocument {
public:
    /// Construction is through Create() to surface errors.
    ///
    /// @param projectRelativePath  Normalized project-relative path (e.g.
    ///     "Scenes/Main.ductscene"). Must pass
    ///     EditorDocumentId::ValidateRelativePath() or Create() returns Err.
    /// @param absoluteSavePath     Absolute file-system path for Save().
    ///     May be empty for a document that has never been saved.
    /// @param world                Borrowed SceneWorld (must outlive this doc).
    /// @param serializer           Borrowed SceneSerializer (must outlive).
    /// @param commandStack         Borrowed EditorCommandStack (must outlive).
    ///     Pass the EditContext's command stack so Undo/Redo panels stay in sync.
    /// @param requiresInitialSave  True when the scene was created in-memory
    ///     and not yet written to disk.
    [[nodiscard]] static auto Create(std::string projectRelativePath,
                                     std::filesystem::path absoluteSavePath,
                                     scene::SceneWorld& world,
                                     const scene::SceneSerializer& serializer,
                                     editor_framework::EditorCommandStack& commandStack,
                                     bool requiresInitialSave = false)
        -> Result<std::unique_ptr<SceneDocument>>;

    ~SceneDocument() override = default;
    SceneDocument(const SceneDocument&) = delete;
    auto operator=(const SceneDocument&) -> SceneDocument& = delete;
    SceneDocument(SceneDocument&&) noexcept = default;
    auto operator=(SceneDocument&&) noexcept -> SceneDocument& = default;

    // -----------------------------------------------------------------------
    // IEditorDocument
    // -----------------------------------------------------------------------

    [[nodiscard]] auto Id() const noexcept -> editor_framework::EditorDocumentId override {
        return id_;
    }
    [[nodiscard]] auto Type() const noexcept -> editor_framework::EditorDocumentType override {
        return editor_framework::EditorDocumentType::Scene;
    }
    [[nodiscard]] auto DisplayName() const noexcept -> std::string_view override {
        return displayName_;
    }
    [[nodiscard]] auto SourcePath() const noexcept
        -> std::optional<std::filesystem::path> override;

    /// Write the scene to disk.
    /// Fails explicitly if there is no absolute save path (no-project mode).
    [[nodiscard]] auto Save() -> Result<void> override;

    /// True if the command stack is dirty OR requiresInitialSave is set.
    [[nodiscard]] auto IsDirty() const noexcept -> bool override;

    /// Borrowed reference to the EditContext's command stack.
    [[nodiscard]] auto CommandStack() noexcept -> editor_framework::EditorCommandStack& override {
        return *commandStack_;
    }
    [[nodiscard]] auto CommandContext() noexcept
        -> editor_framework::IEditorCommandContext& override {
        return commandContext_;
    }

private:
    SceneDocument(editor_framework::EditorDocumentId id, std::string displayName,
                  std::filesystem::path absoluteSavePath, scene::SceneWorld& world,
                  const scene::SceneSerializer& serializer,
                  editor_framework::EditorCommandStack& commandStack, bool requiresInitialSave);

    editor_framework::EditorDocumentId id_;
    std::string displayName_;
    std::filesystem::path absoluteSavePath_;

    // Borrowed references — outlive the document.
    scene::SceneWorld* world_ = nullptr;
    const scene::SceneSerializer* serializer_ = nullptr;
    editor_framework::EditorCommandStack* commandStack_ = nullptr;  // borrowed; owns NOT

    SceneCommandContext commandContext_;

    bool requiresInitialSave_ = false;
};

} // namespace duct::editor_documents
