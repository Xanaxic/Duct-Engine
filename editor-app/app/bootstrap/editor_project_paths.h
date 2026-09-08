#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/project_id.h"

#include <filesystem>

namespace duct::app {
struct EngineContext;
} // namespace duct::app

namespace duct::editor {

struct DefaultSceneLoadPath {
    std::filesystem::path path;
    bool exists = false;
};

[[nodiscard]] auto ResolveDefaultSceneSavePath(const app::EngineContext& engine)
    -> Result<std::filesystem::path>;

[[nodiscard]] auto ResolveDefaultSceneLoadPath(const app::EngineContext& engine)
    -> Result<DefaultSceneLoadPath>;

/// Resolve the global-user editor settings file path:
///   <UserConfig>/Duct/Editor/editor_settings.toml
/// <UserConfig> = %APPDATA% on Windows, $XDG_CONFIG_HOME (or $HOME/.config) on
/// POSIX. Returns Err only when no user-config base can be determined from the
/// environment (so the caller can fall back to in-memory defaults).
[[nodiscard]] auto ResolveSettingsPath() -> Result<std::filesystem::path>;

/// Resolve the global-user product Workspace state path:
///   <UserConfig>/Duct/Editor/editor_workspace.json
[[nodiscard]] auto ResolveGlobalWorkspacePath() -> Result<std::filesystem::path>;

/// Resolve the global-user recent projects index path:
///   <UserConfig>/Duct/Editor/recent_projects.toml
[[nodiscard]] auto ResolveRecentProjectsPath() -> Result<std::filesystem::path>;

/// Resolve the machine-local project editor config directory:
///   <UserConfig>/Duct/Editor/projects/<ProjectId>/
[[nodiscard]] auto ResolveUserProjectConfigDir(core::ProjectId projectId)
    -> Result<std::filesystem::path>;

/// Resolve the machine-local product Workspace state path:
///   <UserConfig>/Duct/Editor/projects/<ProjectId>/editor_workspace.json
[[nodiscard]] auto ResolveUserProjectWorkspacePath(core::ProjectId projectId)
    -> Result<std::filesystem::path>;

} // namespace duct::editor
