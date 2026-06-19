#pragma once

#include "engine/core/error/result.h"

#include <filesystem>

namespace duct::app {
struct EngineContext;
} // namespace duct::app

namespace duct::scene {
class SceneSerializer;
class SceneWorld;
} // namespace duct::scene

namespace duct::editor {

struct EditorSceneBinding {
    std::filesystem::path scenePath;
    bool loadedFromDisk = false;
    bool requiresInitialSave = false;
};

[[nodiscard]] auto BuildMinimalScene(scene::SceneWorld& sceneWorld) -> Result<void>;

[[nodiscard]] auto OpenProjectDefaultScene(app::EngineContext& engine,
                                           const scene::SceneSerializer& serializer,
                                           EditorSceneBinding& binding) -> Result<void>;

[[nodiscard]] auto OpenEditorStartupScene(app::EngineContext& engine,
                                          const scene::SceneSerializer& serializer,
                                          EditorSceneBinding& binding) -> Result<void>;

[[nodiscard]] auto CanSaveEditorScene(const app::EngineContext& engine,
                                      const EditorSceneBinding& binding) noexcept -> bool;

} // namespace duct::editor
