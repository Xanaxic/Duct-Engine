#pragma once

#include "engine/core/error/result.h"

#include <filesystem>

namespace duct::app {
struct EngineContext;
} // namespace duct::app

namespace duct::editor {

struct EditorDefaultSceneLoadPath {
    std::filesystem::path path;
    bool exists = false;
};

[[nodiscard]] auto ResolveEditorDefaultSceneSavePath(const app::EngineContext& engine)
    -> Result<std::filesystem::path>;

[[nodiscard]] auto ResolveEditorDefaultSceneLoadPath(const app::EngineContext& engine)
    -> Result<EditorDefaultSceneLoadPath>;

} // namespace duct::editor
