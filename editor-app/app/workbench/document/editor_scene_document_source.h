#pragma once

#include "engine/core/error/result.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace duct::scene {
class SceneSerializer;
class SceneWorld;
} // namespace duct::scene

namespace duct::editor {

enum class EditorSceneDocumentSourceKind : std::uint8_t {
    Unsaved,
    ProjectSceneFile,
    ExternalSceneFile,
};

struct EditorSceneDocumentSource {
    EditorSceneDocumentSourceKind kind = EditorSceneDocumentSourceKind::Unsaved;
    std::string suggestedName = "Untitled.ductscene";
    std::filesystem::path absolutePath{};
    std::filesystem::path projectRelativePath{};

    [[nodiscard]] static auto Unsaved(std::string suggestedName) -> EditorSceneDocumentSource;

    [[nodiscard]] static auto ProjectSceneFile(std::filesystem::path absolutePath,
                                               std::filesystem::path projectRelativePath)
        -> EditorSceneDocumentSource;

    [[nodiscard]] static auto ExternalSceneFile(std::filesystem::path absolutePath)
        -> EditorSceneDocumentSource;
};

struct EditorSceneDocumentSaveContext {
    scene::SceneWorld* sceneWorld = nullptr;
    const scene::SceneSerializer* serializer = nullptr;
    std::optional<std::filesystem::path> projectContentRoot;
};

enum class SaveSceneDocumentStatus : std::uint8_t {
    Saved,
    SaveAsRequired,
    PendingNativeDialog,
    Cancelled,
};

struct SaveSceneDocumentResult {
    SaveSceneDocumentStatus status = SaveSceneDocumentStatus::Saved;
    EditorSceneDocumentSource source{};
};

[[nodiscard]] auto
ClassifySceneDocumentPath(const std::filesystem::path& absolutePath,
                          const std::optional<std::filesystem::path>& projectContentRoot)
    -> Result<EditorSceneDocumentSource>;

[[nodiscard]] auto SaveSceneDocument(const EditorSceneDocumentSource& source,
                                     const EditorSceneDocumentSaveContext& context)
    -> Result<SaveSceneDocumentResult>;

[[nodiscard]] auto SaveSceneDocumentAs(const EditorSceneDocumentSource& source,
                                       const EditorSceneDocumentSaveContext& context,
                                       const std::optional<std::filesystem::path>& selectedPath)
    -> Result<SaveSceneDocumentResult>;

} // namespace duct::editor
