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

class ProjectAssets;

class SceneDocument final : public editor_framework::IDocument {
  public:
    [[nodiscard]] static auto Create(SceneDocumentSource source, scene::SceneWorld& world,
                                     const scene::SceneSerializer& serializer,
                                     editor_framework::CommandStack& commandStack,
                                     std::optional<std::filesystem::path> projectContentRoot,
                                     std::uint64_t transientHandle, bool requiresInitialSave,
                                     std::optional<std::filesystem::path> projectRoot = {},
                                     ProjectAssets* projectAssets = nullptr)
        -> Result<std::unique_ptr<SceneDocument>>;

    [[nodiscard]] static auto BuildDocumentIdForSource(const SceneDocumentSource& source,
                                                       std::uint64_t transientHandle)
        -> Result<editor_framework::DocumentId>;

    ~SceneDocument() override = default;
    SceneDocument(const SceneDocument&) = delete;
    auto operator=(const SceneDocument&) -> SceneDocument& = delete;
    SceneDocument(SceneDocument&&) noexcept = default;
    auto operator=(SceneDocument&&) noexcept -> SceneDocument& = default;

    [[nodiscard]] auto Id() const noexcept -> editor_framework::DocumentId override {
        return id_;
    }

    [[nodiscard]] auto Type() const noexcept -> editor_framework::DocumentType override {
        return editor_framework::DocumentType::Scene;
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

    [[nodiscard]] auto CommandStack() noexcept -> editor_framework::CommandStack& override {
        return *commandStack_;
    }

    [[nodiscard]] auto CommandContext() noexcept
        -> editor_framework::ICommandContext& override {
        return commandContext_;
    }

    [[nodiscard]] auto Source() const noexcept -> const SceneDocumentSource& {
        return source_;
    }

  private:
    SceneDocument(editor_framework::DocumentId id, SceneDocumentSource source,
                        std::string displayName, scene::SceneWorld& world,
                        const scene::SceneSerializer& serializer,
                        editor_framework::CommandStack& commandStack,
                        std::optional<std::filesystem::path> projectContentRoot,
                        bool requiresInitialSave);

    [[nodiscard]] auto BuildSaveContext() const -> SceneDocumentSaveContext;
    [[nodiscard]] auto AdmitWrite() const -> Result<void>;
    [[nodiscard]] auto CurrentSaveRevision() const -> Result<std::string>;
    void MarkSaved();
    void ApplyCommittedSource(const SceneDocumentSource& source);

    editor_framework::DocumentId id_;
    SceneDocumentSource source_;
    std::string displayName_;
    scene::SceneWorld* world_ = nullptr;
    const scene::SceneSerializer* serializer_ = nullptr;
    editor_framework::CommandStack* commandStack_ = nullptr;
    std::optional<std::filesystem::path> projectContentRoot_;
    std::optional<std::filesystem::path> projectRoot_;
    ProjectAssets* projectAssets_ = nullptr;
    editor_documents::SceneCommandContext commandContext_;
    bool requiresInitialSave_ = false;
};

} // namespace duct::editor
