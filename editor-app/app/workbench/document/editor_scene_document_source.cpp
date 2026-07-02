#include "editor_scene_document_source.h"

#include "editor_scene_file_io.h"

#include "engine/core/error/error_code.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto WeaklyCanonical(const std::filesystem::path& path, std::string_view label)
    -> Result<std::filesystem::path> {
    std::error_code ec;
    auto canonical = std::filesystem::weakly_canonical(path, ec);
    if (ec) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath, std::string("Scene document source cannot canonicalize ") +
                                        std::string(label) + " '" + path.string() +
                                        "': " + ec.message());
    }
    return Result<std::filesystem::path>::Ok(std::move(canonical));
}

[[nodiscard]] auto PathEscapesRoot(const std::filesystem::path& relative) -> bool {
    if (relative.empty() || relative.is_absolute()) {
        return true;
    }
    for (const auto& part : relative) {
        if (part == "..") {
            return true;
        }
    }
    return false;
}

[[nodiscard]] auto WriteSceneDocumentToPath(const std::filesystem::path& path,
                                            const EditorSceneDocumentSaveContext& context)
    -> Result<void> {
    if (context.sceneWorld == nullptr || context.serializer == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene document save requires sceneWorld and serializer");
    }
    if (path.empty()) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "Scene document save requires a non-empty path");
    }

    auto bytes = context.serializer->Save(*context.sceneWorld);
    if (bytes.IsErr()) {
        return Result<void>::Err(bytes.GetError(), "Scene document save serialize: " +
                                                       std::string(bytes.GetMessage()));
    }

    const auto& data = bytes.Unwrap();
    return WriteBinaryFileAtomic(path, std::span<const std::byte>{data});
}

} // namespace

auto EditorSceneDocumentSource::Unsaved(std::string name) -> EditorSceneDocumentSource {
    if (name.empty()) {
        name = "Untitled.ductscene";
    }
    return EditorSceneDocumentSource{
        .kind = EditorSceneDocumentSourceKind::Unsaved,
        .suggestedName = std::move(name),
    };
}

auto EditorSceneDocumentSource::ProjectSceneFile(std::filesystem::path absolutePath,
                                                 std::filesystem::path projectRelativePath)
    -> EditorSceneDocumentSource {
    return EditorSceneDocumentSource{
        .kind = EditorSceneDocumentSourceKind::ProjectSceneFile,
        .suggestedName = projectRelativePath.filename().string(),
        .absolutePath = std::move(absolutePath),
        .projectRelativePath = std::move(projectRelativePath),
    };
}

auto EditorSceneDocumentSource::ExternalSceneFile(std::filesystem::path absolutePath)
    -> EditorSceneDocumentSource {
    return EditorSceneDocumentSource{
        .kind = EditorSceneDocumentSourceKind::ExternalSceneFile,
        .suggestedName = absolutePath.filename().string(),
        .absolutePath = std::move(absolutePath),
    };
}

auto ClassifySceneDocumentPath(const std::filesystem::path& absolutePath,
                               const std::optional<std::filesystem::path>& projectContentRoot)
    -> Result<EditorSceneDocumentSource> {
    if (absolutePath.empty()) {
        return Result<EditorSceneDocumentSource>::Err(ErrorCode::InvalidPath,
                                                      "Scene document path must not be empty");
    }

    auto canonicalPath = WeaklyCanonical(absolutePath, "scene path");
    if (canonicalPath.IsErr()) {
        return Result<EditorSceneDocumentSource>::Err(canonicalPath.GetError(),
                                                      std::string(canonicalPath.GetMessage()));
    }
    auto pathValue = std::move(canonicalPath).Unwrap();

    if (projectContentRoot.has_value() && !projectContentRoot->empty()) {
        auto canonicalRoot = WeaklyCanonical(*projectContentRoot, "project content root");
        if (canonicalRoot.IsErr()) {
            return Result<EditorSceneDocumentSource>::Err(canonicalRoot.GetError(),
                                                          std::string(canonicalRoot.GetMessage()));
        }

        std::error_code ec;
        auto relative = std::filesystem::relative(pathValue, canonicalRoot.Unwrap(), ec);
        if (!ec && !PathEscapesRoot(relative) && relative != ".") {
            return Result<EditorSceneDocumentSource>::Ok(
                EditorSceneDocumentSource::ProjectSceneFile(std::move(pathValue),
                                                            std::move(relative)));
        }
    }

    return Result<EditorSceneDocumentSource>::Ok(
        EditorSceneDocumentSource::ExternalSceneFile(std::move(pathValue)));
}

auto SaveSceneDocument(const EditorSceneDocumentSource& source,
                       const EditorSceneDocumentSaveContext& context)
    -> Result<SaveSceneDocumentResult> {
    if (source.kind == EditorSceneDocumentSourceKind::Unsaved) {
        return Result<SaveSceneDocumentResult>::Ok(SaveSceneDocumentResult{
            .status = SaveSceneDocumentStatus::SaveAsRequired,
            .source = source,
        });
    }

    auto wrote = WriteSceneDocumentToPath(source.absolutePath, context);
    if (wrote.IsErr()) {
        return Result<SaveSceneDocumentResult>::Err(wrote.GetError(),
                                                    std::string(wrote.GetMessage()));
    }
    return Result<SaveSceneDocumentResult>::Ok(SaveSceneDocumentResult{
        .status = SaveSceneDocumentStatus::Saved,
        .source = source,
    });
}

auto SaveSceneDocumentAs(const EditorSceneDocumentSource& source,
                         const EditorSceneDocumentSaveContext& context,
                         const std::optional<std::filesystem::path>& selectedPath)
    -> Result<SaveSceneDocumentResult> {
    if (!selectedPath.has_value()) {
        return Result<SaveSceneDocumentResult>::Ok(SaveSceneDocumentResult{
            .status = SaveSceneDocumentStatus::Cancelled,
            .source = source,
        });
    }

    auto wrote = WriteSceneDocumentToPath(*selectedPath, context);
    if (wrote.IsErr()) {
        return Result<SaveSceneDocumentResult>::Err(wrote.GetError(),
                                                    std::string(wrote.GetMessage()));
    }

    auto classified = ClassifySceneDocumentPath(*selectedPath, context.projectContentRoot);
    if (classified.IsErr()) {
        return Result<SaveSceneDocumentResult>::Err(classified.GetError(),
                                                    std::string(classified.GetMessage()));
    }

    return Result<SaveSceneDocumentResult>::Ok(SaveSceneDocumentResult{
        .status = SaveSceneDocumentStatus::Saved,
        .source = std::move(classified).Unwrap(),
    });
}

} // namespace duct::editor
