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

/// Resolve the global-user editor settings file path:
///   <UserConfig>/Duct/Editor/editor_settings.json
/// <UserConfig> = %APPDATA% on Windows, $XDG_CONFIG_HOME (or $HOME/.config) on
/// POSIX. Returns Err only when no user-config base can be determined from the
/// environment (so the caller can fall back to in-memory defaults).
[[nodiscard]] auto ResolveEditorSettingsPath() -> Result<std::filesystem::path>;

} // namespace duct::editor
