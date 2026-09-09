#pragma once

#include "engine/core/error/result.h"

#include <filesystem>

namespace duct::app {
struct EngineContext;
} // namespace duct::app

namespace duct::scene {
class Serializer;
class SceneWorld;
struct LoadReport;
} // namespace duct::scene

namespace duct::editor {

struct SceneBinding {
    std::filesystem::path scenePath{};
    bool loadedFromDisk = false;
    bool requiresInitialSave = false;
};

[[nodiscard]] auto OpenProjectDefaultScene(app::EngineContext& engine,
                                           const scene::Serializer& serializer,
                                           SceneBinding& binding)
    -> Result<scene::LoadReport>;

[[nodiscard]] auto OpenStartupScene(app::EngineContext& engine,
                                          const scene::Serializer& serializer,
                                          SceneBinding& binding)
    -> Result<scene::LoadReport>;

[[nodiscard]] auto CanSaveScene(const app::EngineContext& engine,
                                      const SceneBinding& binding) noexcept -> bool;

} // namespace duct::editor
