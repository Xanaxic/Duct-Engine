#pragma once

#include "editor_scene_binding.h"
#include "editor_scene_document_source.h"

#include "engine/core/error/result.h"
#include "engine/scene/scene_serializer.h"

#include <cstdint>
#include <filesystem>
#include <optional>

namespace duct::editor_framework {
class EditorCommandStack;
class EditorDocumentRegistry;
struct EditorDocumentId;
} // namespace duct::editor_framework

namespace duct::scene {
class SceneSerializer;
class SceneWorld;
} // namespace duct::scene

namespace duct::editor {

struct EditorProjectSession;

class EditorProjectAssets;
class EditorSceneEditCoordinator;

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
    EditorSceneDocumentSource source{};
    // Typed load report of the opened scene; default-empty otherwise.
    scene::SceneLoadReport report{};
};

struct EditorSceneDocumentControllerDesc {
    editor_framework::EditorDocumentRegistry* documents = nullptr;
    scene::SceneWorld* sceneWorld = nullptr;
    const scene::SceneSerializer* serializer = nullptr;
    editor_framework::EditorCommandStack* commandStack = nullptr;
    EditorSceneEditCoordinator* sceneEdit = nullptr;
    EditorSceneBinding* binding = nullptr;
    const EditorProjectSession* projectSession = nullptr;
    EditorProjectAssets* projectAssets = nullptr;
};

class EditorSceneDocumentController {
  public:
    explicit EditorSceneDocumentController(EditorSceneDocumentControllerDesc desc);

    [[nodiscard]] auto SaveActiveScene() -> Result<SaveSceneDocumentStatus>;

    [[nodiscard]] auto SaveActiveSceneAs(const std::optional<std::filesystem::path>& selectedPath)
        -> Result<SaveSceneDocumentStatus>;

    [[nodiscard]] auto
    OpenScene(const std::optional<std::filesystem::path>& selectedPath,
              OpenSceneDirtyPolicy dirtyPolicy = OpenSceneDirtyPolicy::RequireClean)
        -> Result<OpenSceneDocumentResult>;

  private:
    struct ActiveSceneDocument;

    [[nodiscard]] auto Validate() const -> Result<void>;
    [[nodiscard]] auto ProjectContentRoot() const -> std::optional<std::filesystem::path>;
    [[nodiscard]] auto GetActiveSceneDocument() const -> Result<ActiveSceneDocument>;
    [[nodiscard]] auto
    EnsureDocumentIdAvailableForActive(const editor_framework::EditorDocumentId& id) const
        -> Result<void>;
    [[nodiscard]] auto RegisterSavedProjectScene(const EditorSceneDocumentSource& source)
        -> Result<void>;
    void UpdateBindingFromSource(const EditorSceneDocumentSource& source, bool loadedFromDisk,
                                 bool requiresInitialSave) const;

    EditorSceneDocumentControllerDesc desc_{};
};

} // namespace duct::editor
