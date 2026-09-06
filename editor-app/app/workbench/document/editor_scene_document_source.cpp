#include "editor_scene_document_source.h"

#include "editor_scene_file_io.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/hash/sha256.h"
#include "tools/asset_database/asset_database.h"
#include "tools/asset_database/project_asset_write_session.h"
#include <array>
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"

#include <atomic>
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
            ErrorCode::InvalidPath,
            std::string("Scene document source cannot canonicalize ") + std::string(label) + " '" +
                path.string() + "': " + ec.message(),
            duct::ErrorSubsystem::Editor);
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

[[nodiscard]] auto NextSceneSaveRequestId() -> std::uint64_t {
    static std::atomic_uint64_t next = 1;
    return next.fetch_add(1, std::memory_order_relaxed);
}

[[nodiscard]] auto CommitCapturedSceneDocument(SceneDocumentSaveRequest& request,
                                               const EditorSceneDocumentSaveContext& context,
                                               std::string& cleanupDiagnostic) -> Result<void> {
    auto& source = request.source;
    const auto& path = source.absolutePath;
    if (path.empty()) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "Scene document save requires a non-empty path",
                                 duct::ErrorSubsystem::Editor);
    }

    if (source.kind != EditorSceneDocumentSourceKind::ProjectSceneFile) {
        return WriteBinaryFileAtomic(path, request.sceneBytes);
    }
    if (!context.projectRoot) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Project scene save requires its project writer root",
                                 ErrorSubsystem::Editor);
    }
    using namespace asset_database;
    DUCT_TRY_ASSIGN(auto writer, ProjectAssetWriteSession::Begin(*context.projectRoot));
    const auto relative = path.lexically_relative(*context.projectRoot);
    const auto sidecar = SourceMetaPathFor(relative);
    DUCT_TRY_ASSIGN(auto sceneBefore, writer->CaptureBeforeHash(relative));
    DUCT_TRY_ASSIGN(auto metadataBefore, writer->CaptureBeforeHash(sidecar));
    SourceMeta metadata;
    if (metadataBefore.empty()) {
        if (source.sourceAssetId) {
            return Result<void>::Err(ErrorCode::InvalidState, "Scene source identity was removed",
                                     ErrorSubsystem::Editor);
        }
        metadata.assetId = core::GenerateAssetIdV4();
    } else {
        DUCT_TRY_ASSIGN(metadata, LoadSourceMeta(path));
        if (source.sourceAssetId && metadata.assetId != *source.sourceAssetId) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Scene source identity changed since the document was opened",
                                     ErrorSubsystem::Editor);
        }
        if (metadata.imported || !metadata.subassets.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Native scene identity cannot own imported subassets",
                                     ErrorSubsystem::Editor);
        }
        DUCT_TRY(ValidateProjectAssetIdentity(*context.projectRoot, path, metadata.assetId));
    }
    DUCT_TRY_ASSIGN(auto metadataBytes, SerializeSourceMeta(metadata));
    const std::string sidecarExpected = metadataBefore.empty() ? std::string{} : metadataBefore;
    const std::array updates{
        ProjectAssetFileUpdate{relative, std::move(request.sceneBytes), {}, sceneBefore},
        ProjectAssetFileUpdate{sidecar, std::move(metadataBytes), {}, sidecarExpected}};
    const std::atomic_bool cancelled = false;
    DUCT_TRY_ASSIGN(auto committed, writer->Commit(updates, cancelled));
    source.sourceAssetId = metadata.assetId;
    cleanupDiagnostic = std::move(committed.cleanupDiagnostic);
    return Result<void>::Ok();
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
                                                      "Scene document path must not be empty",
                                                      duct::ErrorSubsystem::Editor);
    }

    auto canonicalPath = WeaklyCanonical(absolutePath, "scene path");
    if (canonicalPath.IsErr()) {
        return Result<EditorSceneDocumentSource>::Err(std::move(canonicalPath).TakeError());
    }
    auto pathValue = std::move(canonicalPath).Unwrap();

    if (projectContentRoot.has_value() && !projectContentRoot->empty()) {
        auto canonicalRoot = WeaklyCanonical(*projectContentRoot, "project content root");
        if (canonicalRoot.IsErr()) {
            return Result<EditorSceneDocumentSource>::Err(std::move(canonicalRoot).TakeError());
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

auto CaptureSceneDocumentSaveRequest(const EditorSceneDocumentSource& source,
                                     const EditorSceneDocumentSaveContext& context)
    -> Result<SceneDocumentSaveRequest> {
    if (context.sceneWorld == nullptr || context.serializer == nullptr) {
        return Result<SceneDocumentSaveRequest>::Err(
            ErrorCode::InvalidData, "Scene document save requires sceneWorld and serializer",
            duct::ErrorSubsystem::Editor);
    }
    if (source.kind == EditorSceneDocumentSourceKind::Unsaved) {
        return Result<SceneDocumentSaveRequest>::Err(
            ErrorCode::InvalidData, "Unsaved scene documents require Save As before capture",
            duct::ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto bytes, context.serializer->Save(*context.sceneWorld));
    SceneDocumentSaveRequest request;
    request.requestId = NextSceneSaveRequestId();
    request.capturedRevision = core::FormatSha256Hex(core::Sha256(bytes));
    request.source = source;
    request.sceneBytes = std::move(bytes);
    return Result<SceneDocumentSaveRequest>::Ok(std::move(request));
}

auto CommitSceneDocumentSaveRequest(SceneDocumentSaveRequest& request,
                                    const EditorSceneDocumentSaveContext& context)
    -> Result<SaveSceneDocumentResult> {
    std::string cleanupDiagnostic;
    auto wrote = CommitCapturedSceneDocument(request, context, cleanupDiagnostic);
    if (wrote.IsErr()) {
        return Result<SaveSceneDocumentResult>::Err(std::move(wrote).TakeError());
    }
    return Result<SaveSceneDocumentResult>::Ok(SaveSceneDocumentResult{
        .status = SaveSceneDocumentStatus::Saved,
        .source = request.source,
        .cleanupDiagnostic = std::move(cleanupDiagnostic),
        .requestId = request.requestId,
        .capturedRevision = request.capturedRevision,
    });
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

    DUCT_TRY_ASSIGN(auto request, CaptureSceneDocumentSaveRequest(source, context));
    return CommitSceneDocumentSaveRequest(request, context);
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

    DUCT_TRY_ASSIGN(auto classified,
                    ClassifySceneDocumentPath(*selectedPath, context.projectContentRoot));
    if (classified.absolutePath == source.absolutePath) {
        classified.sourceAssetId = source.sourceAssetId;
    }
    DUCT_TRY_ASSIGN(auto request, CaptureSceneDocumentSaveRequest(classified, context));
    return CommitSceneDocumentSaveRequest(request, context);
}

} // namespace duct::editor
