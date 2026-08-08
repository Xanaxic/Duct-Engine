#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/project_id.h"

#include <filesystem>

namespace duct::app {
struct EngineContext;
} // namespace duct::app

namespace duct::config {
struct Project;
} // namespace duct::config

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
///   <UserConfig>/Duct/Editor/editor_settings.toml
/// <UserConfig> = %APPDATA% on Windows, $XDG_CONFIG_HOME (or $HOME/.config) on
/// POSIX. Returns Err only when no user-config base can be determined from the
/// environment (so the caller can fall back to in-memory defaults).
[[nodiscard]] auto ResolveEditorSettingsPath() -> Result<std::filesystem::path>;

/// Resolve the global-user editor layout file path:
///   <UserConfig>/Duct/Editor/layout.ini
[[nodiscard]] auto ResolveEditorGlobalLayoutPath() -> Result<std::filesystem::path>;

/// Resolve the global-user versioned product workspace layout path:
///   <UserConfig>/Duct/Editor/workspace_layout.duct
/// This is intentionally separate from legacy layout.ini while the formal product path migrates.
[[nodiscard]] auto ResolveEditorGlobalWorkspaceLayoutPath() -> Result<std::filesystem::path>;

/// Resolve the global-user recent projects index path:
///   <UserConfig>/Duct/Editor/recent_projects.toml
[[nodiscard]] auto ResolveEditorRecentProjectsPath() -> Result<std::filesystem::path>;

/// Resolve the machine-local project editor config directory:
///   <UserConfig>/Duct/Editor/projects/<ProjectId>/
[[nodiscard]] auto ResolveEditorUserProjectConfigDir(core::ProjectId projectId)
    -> Result<std::filesystem::path>;

/// Resolve the machine-local project layout file path:
///   <UserConfig>/Duct/Editor/projects/<ProjectId>/layout.ini
[[nodiscard]] auto ResolveEditorUserProjectLayoutPath(core::ProjectId projectId)
    -> Result<std::filesystem::path>;

/// Resolve the machine-local versioned product workspace layout path:
///   <UserConfig>/Duct/Editor/projects/<ProjectId>/workspace_layout.duct
[[nodiscard]] auto ResolveEditorUserProjectWorkspaceLayoutPath(core::ProjectId projectId)
    -> Result<std::filesystem::path>;

/// Resolve the project-recommended layout file path:
///   <ProjectRoot>/.duct/editor/default_layout.ini
[[nodiscard]] auto ResolveEditorProjectRecommendedLayoutPath(const config::Project& project)
    -> Result<std::filesystem::path>;

} // namespace duct::editor
