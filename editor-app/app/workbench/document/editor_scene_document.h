#pragma once

#include "editor_scene_document_source.h"

#include "engine/core/error/result.h"
#include "engine/ui/editor_documents/scene_command_context.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_document.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace duct::scene {
class SceneSerializer;
class SceneWorld;
} // namespace duct::scene

namespace duct::editor {

class EditorProjectAssets;

class EditorSceneDocument final : public editor_framework::IEditorDocument {
  public:
    [[nodiscard]] static auto Create(EditorSceneDocumentSource source, scene::SceneWorld& world,
                                     const scene::SceneSerializer& serializer,
                                     editor_framework::EditorCommandStack& commandStack,
                                     std::optional<std::filesystem::path> projectContentRoot,
                                     std::uint64_t transientHandle, bool requiresInitialSave,
                                     std::optional<std::filesystem::path> projectRoot = {},
                                     EditorProjectAssets* projectAssets = nullptr)
        -> Result<std::unique_ptr<EditorSceneDocument>>;

    [[nodiscard]] static auto BuildDocumentIdForSource(const EditorSceneDocumentSource& source,
                                                       std::uint64_t transientHandle)
        -> Result<editor_framework::EditorDocumentId>;

    ~EditorSceneDocument() override = default;
    EditorSceneDocument(const EditorSceneDocument&) = delete;
    auto operator=(const EditorSceneDocument&) -> EditorSceneDocument& = delete;
    EditorSceneDocument(EditorSceneDocument&&) noexcept = default;
    auto operator=(EditorSceneDocument&&) noexcept -> EditorSceneDocument& = default;

    [[nodiscard]] auto Id() const noexcept -> editor_framework::EditorDocumentId override {
        return id_;
    }

    [[nodiscard]] auto Type() const noexcept -> editor_framework::EditorDocumentType override {
        return editor_framework::EditorDocumentType::Scene;
    }

    [[nodiscard]] auto DisplayName() const noexcept -> std::string_view override {
        return displayName_;
    }

    [[nodiscard]] auto SourcePath() const noexcept -> std::optional<std::filesystem::path> override;

    [[nodiscard]] auto Save() -> Result<void> override;

    [[nodiscard]] auto SaveScene() -> Result<SaveSceneDocumentResult>;

    [[nodiscard]] auto SaveAs(const std::optional<std::filesystem::path>& selectedPath)
        -> Result<SaveSceneDocumentResult>;

    [[nodiscard]] auto CaptureSaveRequest() -> Result<SceneDocumentSaveRequest>;

    [[nodiscard]] auto CompleteSaveRequest(SceneDocumentSaveRequest request)
        -> Result<SaveSceneDocumentResult>;

    [[nodiscard]] auto RelocateProjectSource(std::filesystem::path absolutePath,
                                             std::filesystem::path projectRelativePath)
        -> Result<void>;

    [[nodiscard]] auto SourceRevision() const -> Result<std::string>;

    [[nodiscard]] auto IsDirty() const noexcept -> bool override;

    [[nodiscard]] auto CommandStack() noexcept -> editor_framework::EditorCommandStack& override {
        return *commandStack_;
    }

    [[nodiscard]] auto CommandContext() noexcept
        -> editor_framework::IEditorCommandContext& override {
        return commandContext_;
    }

    [[nodiscard]] auto Source() const noexcept -> const EditorSceneDocumentSource& {
        return source_;
    }

  private:
    EditorSceneDocument(editor_framework::EditorDocumentId id, EditorSceneDocumentSource source,
                        std::string displayName, scene::SceneWorld& world,
                        const scene::SceneSerializer& serializer,
                        editor_framework::EditorCommandStack& commandStack,
                        std::optional<std::filesystem::path> projectContentRoot,
                        bool requiresInitialSave);

    [[nodiscard]] auto BuildSaveContext() const -> EditorSceneDocumentSaveContext;
    [[nodiscard]] auto AdmitWrite() const -> Result<void>;
    [[nodiscard]] auto CurrentSaveRevision() const -> Result<std::string>;
    void MarkSaved();
    void ApplyCommittedSource(const EditorSceneDocumentSource& source);

    editor_framework::EditorDocumentId id_;
    EditorSceneDocumentSource source_;
    std::string displayName_;
    scene::SceneWorld* world_ = nullptr;
    const scene::SceneSerializer* serializer_ = nullptr;
    editor_framework::EditorCommandStack* commandStack_ = nullptr;
    std::optional<std::filesystem::path> projectContentRoot_;
    std::optional<std::filesystem::path> projectRoot_;
    EditorProjectAssets* projectAssets_ = nullptr;
    editor_documents::SceneCommandContext commandContext_;
    bool requiresInitialSave_ = false;
};

} // namespace duct::editor
