#pragma once

#include "editor_scene_binding.h"
#include "editor_scene_document_source.h"

#include "engine/core/error/result.h"
#include "engine/scene/scene_serializer.h"

#include <cstdint>
#include <filesystem>
#include <optional>

namespace duct::editor_framework {
class CommandStack;
class DocumentRegistry;
struct DocumentId;
} // namespace duct::editor_framework

namespace duct::scene {
class SceneSerializer;
class SceneWorld;
} // namespace duct::scene

namespace duct::editor {

struct ProjectSession;

class ProjectAssets;
class SceneEditCoordinator;

enum class OpenSceneDocumentStatus : std::uint8_t {
    Opened,
    PendingNativeDialog,
    Cancelled,
};

enum class OpenSceneDirtyPolicy : std::uint8_t {
    RequireClean,
    ReplaceDirty,
};

struct OpenSceneDocumentResult {
    OpenSceneDocumentStatus status = OpenSceneDocumentStatus::Cancelled;
    SceneDocumentSource source{};
    // Typed load report of the opened scene; default-empty otherwise.
    scene::SceneLoadReport report{};
};

struct SceneDocumentControllerDesc {
    editor_framework::DocumentRegistry* documents = nullptr;
    scene::SceneWorld* sceneWorld = nullptr;
    const scene::SceneSerializer* serializer = nullptr;
    editor_framework::CommandStack* commandStack = nullptr;
    SceneEditCoordinator* sceneEdit = nullptr;
    SceneBinding* binding = nullptr;
    const ProjectSession* projectSession = nullptr;
    ProjectAssets* projectAssets = nullptr;
};

class SceneDocumentController {
  public:
    explicit SceneDocumentController(SceneDocumentControllerDesc desc);

    [[nodiscard]] auto SaveActiveScene() -> Result<SaveSceneDocumentStatus>;

    [[nodiscard]] auto SaveActiveSceneAs(const std::optional<std::filesystem::path>& selectedPath)
        -> Result<SaveSceneDocumentStatus>;

    [[nodiscard]] auto OpenScene(const std::optional<std::filesystem::path>& selectedPath,
              OpenSceneDirtyPolicy dirtyPolicy = OpenSceneDirtyPolicy::RequireClean)
        -> Result<OpenSceneDocumentResult>;

    [[nodiscard]] auto SyncBindingFromActiveDocument() -> Result<void>;

  private:
    struct ActiveSceneDocument;

    [[nodiscard]] auto Validate() const -> Result<void>;
    [[nodiscard]] auto ProjectContentRoot() const -> std::optional<std::filesystem::path>;
    [[nodiscard]] auto GetActiveSceneDocument() const -> Result<ActiveSceneDocument>;
    [[nodiscard]] auto
    EnsureDocumentIdAvailableForActive(const editor_framework::DocumentId& id) const
        -> Result<void>;

    void UpdateBindingFromSource(const SceneDocumentSource& source, bool loadedFromDisk,
                                 bool requiresInitialSave) const;

    SceneDocumentControllerDesc desc_{};
};

} // namespace duct::editor
