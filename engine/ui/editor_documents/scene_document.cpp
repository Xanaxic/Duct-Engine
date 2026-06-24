#include "scene_document.h"

#include "engine/core/error/error_code.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/log/log.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/editor_document_id.h"

namespace duct::editor_documents {

namespace {

constexpr log::Category kLogCategory{"SceneDocument"};

[[nodiscard]] auto ExtractDisplayName(const std::string& projectRelativePath) -> std::string {
    if (projectRelativePath.empty()) {
        return "Untitled";
    }
    // Return the filename portion (last path component).
    const auto slash = projectRelativePath.rfind('/');
    const auto backslash = projectRelativePath.rfind('\\');
    std::size_t lastSep = std::string::npos;
    if (slash != std::string::npos && backslash != std::string::npos) {
        lastSep = (slash > backslash) ? slash : backslash;
    } else if (slash != std::string::npos) {
        lastSep = slash;
    } else {
        lastSep = backslash;
    }
    if (lastSep != std::string::npos && lastSep + 1 < projectRelativePath.size()) {
        return projectRelativePath.substr(lastSep + 1);
    }
    return projectRelativePath;
}

} // namespace

// -----------------------------------------------------------------------------
// SceneDocument private ctor
// -----------------------------------------------------------------------------

SceneDocument::SceneDocument(editor_framework::EditorDocumentId id, std::string displayName,
                             std::filesystem::path absoluteSavePath, scene::SceneWorld& world,
                             const scene::SceneSerializer& serializer,
                             editor_framework::EditorCommandStack& commandStack,
                             bool requiresInitialSave)
    : id_(std::move(id)), displayName_(std::move(displayName)),
      absoluteSavePath_(std::move(absoluteSavePath)), world_(&world), serializer_(&serializer),
      commandStack_(&commandStack), commandContext_(world),
      requiresInitialSave_(requiresInitialSave) {}

// -----------------------------------------------------------------------------
// SceneDocument::Create
// -----------------------------------------------------------------------------

auto SceneDocument::Create(std::string projectRelativePath, std::filesystem::path absoluteSavePath,
                           scene::SceneWorld& world, const scene::SceneSerializer& serializer,
                           editor_framework::EditorCommandStack& commandStack,
                           bool requiresInitialSave) -> Result<std::unique_ptr<SceneDocument>> {
    // Validate the path before building the id.
    if (auto valid = editor_framework::EditorDocumentId::ValidateRelativePath(projectRelativePath);
        valid.IsErr()) {
        return Result<std::unique_ptr<SceneDocument>>::Err(
            valid.GetError(), "SceneDocument::Create: " + std::string(valid.GetMessage()));
    }

    auto id = editor_framework::EditorDocumentId::FromRelativePath(
        editor_framework::EditorDocumentType::Scene, projectRelativePath);

    std::string displayName = ExtractDisplayName(projectRelativePath);
    auto doc = std::unique_ptr<SceneDocument>(
        new SceneDocument(std::move(id), std::move(displayName), std::move(absoluteSavePath), world,
                          serializer, commandStack, requiresInitialSave));
    return Result<std::unique_ptr<SceneDocument>>::Ok(std::move(doc));
}

// -----------------------------------------------------------------------------
// IEditorDocument overrides
// -----------------------------------------------------------------------------

auto SceneDocument::SourcePath() const noexcept -> std::optional<std::filesystem::path> {
    if (absoluteSavePath_.empty()) {
        return std::nullopt;
    }
    return absoluteSavePath_;
}

auto SceneDocument::Save() -> Result<void> {
    if (absoluteSavePath_.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SceneDocument::Save: no save path — project mode required");
    }
    if (world_ == nullptr || serializer_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SceneDocument::Save: scene or serializer unavailable");
    }

    auto bytes = serializer_->Save(*world_);
    if (bytes.IsErr()) {
        return Result<void>::Err(bytes.GetError(), "SceneDocument::Save serialize: " +
                                                       std::string(bytes.GetMessage()));
    }

    const auto& data = bytes.Unwrap();
    if (auto wrote = io::WriteBinaryFileAtomic(absoluteSavePath_, data, "SceneDocument");
        wrote.IsErr()) {
        return Result<void>::Err(wrote.GetError(),
                                 "SceneDocument::Save write: " + std::string(wrote.GetMessage()));
    }

    requiresInitialSave_ = false;
    commandStack_->MarkSavePoint();
    DUCT_LOG_INFO(kLogCategory, "Scene saved to %s (%zu bytes)", absoluteSavePath_.string().c_str(),
                  data.size());
    return Result<void>::Ok();
}

auto SceneDocument::IsDirty() const noexcept -> bool {
    return requiresInitialSave_ || (commandStack_ != nullptr && commandStack_->IsDirty());
}

} // namespace duct::editor_documents
