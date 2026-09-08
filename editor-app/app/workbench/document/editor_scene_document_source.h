#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/asset_id.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace duct::scene {
class SceneSerializer;
class SceneWorld;
} // namespace duct::scene

namespace duct::editor {

enum class SceneDocumentSourceKind : std::uint8_t {
    Unsaved,
    ProjectSceneFile,
    ExternalSceneFile,
};

struct SceneDocumentSource {
    SceneDocumentSourceKind kind = SceneDocumentSourceKind::Unsaved;
    std::string suggestedName = "Untitled.ductscene";
    std::filesystem::path absolutePath{};
    std::filesystem::path projectRelativePath{};
    std::optional<core::AssetId> sourceAssetId{};

    [[nodiscard]] static auto Unsaved(std::string suggestedName) -> SceneDocumentSource;

    [[nodiscard]] static auto ProjectSceneFile(std::filesystem::path absolutePath,
                                               std::filesystem::path projectRelativePath)
        -> SceneDocumentSource;

    [[nodiscard]] static auto ExternalSceneFile(std::filesystem::path absolutePath)
        -> SceneDocumentSource;
};

struct SceneDocumentSaveContext {
    scene::SceneWorld* sceneWorld = nullptr;
    const scene::SceneSerializer* serializer = nullptr;
    std::optional<std::filesystem::path> projectContentRoot{};
    std::optional<std::filesystem::path> projectRoot{};
};

enum class SaveSceneDocumentStatus : std::uint8_t {
    Saved,
    Accepted,
    Saving,
    Failed,
    SaveAsRequired,
    PendingNativeDialog,
    Cancelled,
};

struct SceneDocumentSaveRequest {
    std::uint64_t requestId = 0;
    std::string capturedRevision{};
    SceneDocumentSource source{};
    std::vector<std::byte> sceneBytes{};
};

struct SaveSceneDocumentResult {
    SaveSceneDocumentStatus status = SaveSceneDocumentStatus::Failed;
    SceneDocumentSource source{};
    std::string cleanupDiagnostic{};
    std::uint64_t requestId = 0;
    std::string capturedRevision{};
};

[[nodiscard]] auto
ClassifySceneDocumentPath(const std::filesystem::path& absolutePath,
                          const std::optional<std::filesystem::path>& projectContentRoot)
    -> Result<SceneDocumentSource>;

[[nodiscard]] auto SaveSceneDocument(const SceneDocumentSource& source,
                                     const SceneDocumentSaveContext& context)
    -> Result<SaveSceneDocumentResult>;

[[nodiscard]] auto SaveSceneDocumentAs(const SceneDocumentSource& source,
                                       const SceneDocumentSaveContext& context,
                                       const std::optional<std::filesystem::path>& selectedPath)
    -> Result<SaveSceneDocumentResult>;

[[nodiscard]] auto CaptureSceneDocumentSaveRequest(const SceneDocumentSource& source,
                                                   const SceneDocumentSaveContext& context)
    -> Result<SceneDocumentSaveRequest>;

[[nodiscard]] auto CommitSceneDocumentSaveRequest(SceneDocumentSaveRequest& request,
                                                  const SceneDocumentSaveContext& context)
    -> Result<SaveSceneDocumentResult>;

} // namespace duct::editor
