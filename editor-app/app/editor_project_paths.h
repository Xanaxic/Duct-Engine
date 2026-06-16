#pragma once

#include "engine/core/error/result.h"

#include <filesystem>

namespace duct::app {
struct EngineContext;
} // namespace duct::app

namespace duct::editor {

[[nodiscard]] auto ResolveEditorDefaultSceneSavePath(const app::EngineContext& engine)
    -> Result<std::filesystem::path>;

} // namespace duct::editor
