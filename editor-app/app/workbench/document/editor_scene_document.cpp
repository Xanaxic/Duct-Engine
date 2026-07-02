#include "editor_scene_document.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/editor_framework/editor_document_id.h"
#include "engine/ui/editor_framework/editor_document_types.h"

#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto DisplayNameForSource(const EditorSceneDocumentSource& source) -> std::string {
    if (!source.suggestedName.empty()) {
        return source.suggestedName;
    }
    if (!source.projectRelativePath.empty()) {
        return source.projectRelativePath.filename().string();
    }
    if (!source.absolutePath.empty()) {
        return source.absolutePath.filename().string();
    }
    return "Untitled.ductscene";
}

} // namespace

auto EditorSceneDocument::BuildDocumentIdForSource(const EditorSceneDocumentSource& source,
                                                   std::uint64_t transientHandle)
    -> Result<editor_framework::EditorDocumentId> {
    using editor_framework::EditorDocumentId;
    using editor_framework::EditorDocumentType;

    switch (source.kind) {
    case EditorSceneDocumentSourceKind::Unsaved: {
        auto id = EditorDocumentId::FromTransient(EditorDocumentType::Scene, transientHandle);
        if (auto valid = id.Validate(); valid.IsErr()) {
            return Result<EditorDocumentId>::Err(valid.GetError(),
                                                 "EditorSceneDocument unsaved id: " +
                                                     std::string(valid.GetMessage()));
        }
        return Result<EditorDocumentId>::Ok(std::move(id));
    }

    case EditorSceneDocumentSourceKind::ProjectSceneFile: {
        const auto relative = source.projectRelativePath.generic_string();
        auto id = EditorDocumentId::FromRelativePath(EditorDocumentType::Scene, relative);
        if (auto valid = id.Validate(); valid.IsErr()) {
            return Result<EditorDocumentId>::Err(valid.GetError(),
                                                 "EditorSceneDocument project id: " +
                                                     std::string(valid.GetMessage()));
        }
        return Result<EditorDocumentId>::Ok(std::move(id));
    }

    case EditorSceneDocumentSourceKind::ExternalSceneFile: {
        auto id = EditorDocumentId::FromExternalPath(EditorDocumentType::Scene,
                                                     source.absolutePath.string());
        if (auto valid = id.Validate(); valid.IsErr()) {
            return Result<EditorDocumentId>::Err(valid.GetError(),
                                                 "EditorSceneDocument external id: " +
                                                     std::string(valid.GetMessage()));
        }
        return Result<EditorDocumentId>::Ok(std::move(id));
    }
    }

    return Result<EditorDocumentId>::Err(ErrorCode::InvalidData,
                                         "EditorSceneDocument: unknown source kind");
}

auto EditorSceneDocument::Create(EditorSceneDocumentSource source, scene::SceneWorld& world,
                                 const scene::SceneSerializer& serializer,
                                 editor_framework::EditorCommandStack& commandStack,
                                 std::optional<std::filesystem::path> projectContentRoot,
                                 std::uint64_t transientHandle, bool requiresInitialSave)
    -> Result<std::unique_ptr<EditorSceneDocument>> {
    auto id = BuildDocumentIdForSource(source, transientHandle);
    if (id.IsErr()) {
        return Result<std::unique_ptr<EditorSceneDocument>>::Err(id.GetError(),
                                                                 std::string(id.GetMessage()));
    }

    auto displayName = DisplayNameForSource(source);
    auto document = std::unique_ptr<EditorSceneDocument>(new EditorSceneDocument(
        std::move(id).Unwrap(), std::move(source), std::move(displayName), world, serializer,
        commandStack, std::move(projectContentRoot), requiresInitialSave));
    return Result<std::unique_ptr<EditorSceneDocument>>::Ok(std::move(document));
}

EditorSceneDocument::EditorSceneDocument(editor_framework::EditorDocumentId id,
                                         EditorSceneDocumentSource source, std::string displayName,
                                         scene::SceneWorld& world,
                                         const scene::SceneSerializer& serializer,
                                         editor_framework::EditorCommandStack& commandStack,
                                         std::optional<std::filesystem::path> projectContentRoot,
                                         bool requiresInitialSave)
    : id_(std::move(id)), source_(std::move(source)), displayName_(std::move(displayName)),
      world_(&world), serializer_(&serializer), commandStack_(&commandStack),
      projectContentRoot_(std::move(projectContentRoot)), commandContext_(world),
      requiresInitialSave_(requiresInitialSave) {}

auto EditorSceneDocument::SourcePath() const noexcept -> std::optional<std::filesystem::path> {
    if (source_.kind == EditorSceneDocumentSourceKind::Unsaved) {
        return std::nullopt;
    }
    return source_.absolutePath;
}

auto EditorSceneDocument::BuildSaveContext() const -> EditorSceneDocumentSaveContext {
    return EditorSceneDocumentSaveContext{
        .sceneWorld = world_,
        .serializer = serializer_,
        .projectContentRoot = projectContentRoot_,
    };
}

void EditorSceneDocument::MarkSaved() {
    requiresInitialSave_ = false;
    if (commandStack_ != nullptr) {
        commandStack_->MarkSavePoint();
    }
}

auto EditorSceneDocument::Save() -> Result<void> {
    auto saved = SaveSceneDocument(source_, BuildSaveContext());
    if (saved.IsErr()) {
        return Result<void>::Err(saved.GetError(), std::string(saved.GetMessage()));
    }

    const auto status = saved.Unwrap().status;
    if (status == SaveSceneDocumentStatus::SaveAsRequired) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorSceneDocument::Save: SaveAs required");
    }
    if (status != SaveSceneDocumentStatus::Saved) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorSceneDocument::Save: unexpected save status");
    }

    MarkSaved();
    return Result<void>::Ok();
}

auto EditorSceneDocument::SaveAs(const std::optional<std::filesystem::path>& selectedPath)
    -> Result<SaveSceneDocumentResult> {
    auto saved = SaveSceneDocumentAs(source_, BuildSaveContext(), selectedPath);
    if (saved.IsErr()) {
        return Result<SaveSceneDocumentResult>::Err(saved.GetError(),
                                                    std::string(saved.GetMessage()));
    }

    auto result = std::move(saved).Unwrap();
    if (result.status == SaveSceneDocumentStatus::Cancelled) {
        return Result<SaveSceneDocumentResult>::Ok(std::move(result));
    }
    if (result.status != SaveSceneDocumentStatus::Saved) {
        return Result<SaveSceneDocumentResult>::Err(
            ErrorCode::InvalidData, "EditorSceneDocument::SaveAs: unexpected save status");
    }

    auto id = BuildDocumentIdForSource(result.source, 0);
    if (id.IsErr()) {
        return Result<SaveSceneDocumentResult>::Err(id.GetError(), std::string(id.GetMessage()));
    }

    source_ = result.source;
    id_ = std::move(id).Unwrap();
    displayName_ = DisplayNameForSource(source_);
    MarkSaved();
    result.source = source_;
    return Result<SaveSceneDocumentResult>::Ok(std::move(result));
}

auto EditorSceneDocument::IsDirty() const noexcept -> bool {
    return requiresInitialSave_ || (commandStack_ != nullptr && commandStack_->IsDirty());
}

} // namespace duct::editor
