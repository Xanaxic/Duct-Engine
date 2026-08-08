#include "editor_project_paths.h"

#include "engine/application/engine_context.h"
#include "engine/core/config/project_config.h"
#include "engine/core/error/error_code.h"
#include "engine/core/identity/typed_guid.h"
#include "engine/core/io/vfs.h"

#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

struct ResolvedDefaultScenePath {
    std::string virtualPath;
    std::filesystem::path physicalPath;
};

// Read an environment variable, returning an empty optional when unset/empty.
// Uses _dupenv_s on MSVC (std::getenv trips the C4996 deprecation, which is a
// build error under warnings-as-errors) and std::getenv elsewhere.
[[nodiscard]] auto EnvVar(const char* name) -> std::optional<std::filesystem::path> {
#if defined(_MSC_VER)
    char* buffer = nullptr;
    std::size_t size = 0;
    if (_dupenv_s(&buffer, &size, name) != 0 || buffer == nullptr) {
        return std::nullopt;
    }
    std::optional<std::filesystem::path> result;
    if (buffer[0] != '\0') {
        result = std::filesystem::path{buffer};
    }
    std::free(buffer);
    return result;
#else
    const char* value = std::getenv(name);
    if (value == nullptr || value[0] == '\0') {
        return std::nullopt;
    }
    return std::filesystem::path{value};
#endif
}

// Resolve the OS user-config base directory (<UserConfig>).
//   Windows: %APPDATA%
//   POSIX:   $XDG_CONFIG_HOME, else $HOME/.config
[[nodiscard]] auto ResolveUserConfigBase() -> Result<std::filesystem::path> {
#if defined(_WIN32)
    if (auto appData = EnvVar("APPDATA")) {
        return Result<std::filesystem::path>::Ok(std::move(*appData));
    }
    return Result<std::filesystem::path>::Err(
        ErrorCode::InvalidPath, "Cannot resolve user config dir: %APPDATA% is not set",
        duct::ErrorSubsystem::Editor);
#else
    if (auto xdg = EnvVar("XDG_CONFIG_HOME")) {
        return Result<std::filesystem::path>::Ok(std::move(*xdg));
    }
    if (auto home = EnvVar("HOME")) {
        return Result<std::filesystem::path>::Ok(*home / ".config");
    }
    return Result<std::filesystem::path>::Err(
        ErrorCode::InvalidPath,
        "Cannot resolve user config dir: neither $XDG_CONFIG_HOME nor $HOME is set",
        duct::ErrorSubsystem::Editor);
#endif
}

auto ResolveEditorDefaultScenePath(const app::EngineContext& engine, std::string_view operation)
    -> Result<ResolvedDefaultScenePath> {
    if (engine.project == nullptr) {
        return Result<ResolvedDefaultScenePath>::Err(
            ErrorCode::InvalidData, "Project is required to " + std::string(operation) + " scene",
            duct::ErrorSubsystem::Editor);
    }
    if (engine.vfs == nullptr) {
        return Result<ResolvedDefaultScenePath>::Err(
            ErrorCode::InvalidData, "VFS is required to resolve project scene path",
            duct::ErrorSubsystem::Editor);
    }

    const std::string virtualPath = "/project/" + engine.project->defaultScene.generic_string();
    auto vfsPath = engine.vfs->Resolve(virtualPath);
    if (vfsPath.IsErr()) {
        return duct::PropagateError(std::move(vfsPath).TakeError(),
                                    "Project scene VFS resolve failed");
    }

    auto projectPath = config::ResolveProjectDefaultScenePath(*engine.project);
    if (projectPath.IsErr()) {
        return Result<ResolvedDefaultScenePath>::Err(std::move(projectPath).TakeError());
    }

    const auto vfsResolved = vfsPath.Unwrap().lexically_normal();
    const auto projectResolved = projectPath.Unwrap().lexically_normal();
    if (vfsResolved != projectResolved) {
        return Result<ResolvedDefaultScenePath>::Err(
            ErrorCode::InvalidPath,
            "Project VFS mount does not match project content root for default scene",
            duct::ErrorSubsystem::Editor);
    }

    return Result<ResolvedDefaultScenePath>::Ok(
        ResolvedDefaultScenePath{.virtualPath = virtualPath, .physicalPath = projectResolved});
}

} // namespace

auto ResolveEditorDefaultSceneSavePath(const app::EngineContext& engine)
    -> Result<std::filesystem::path> {
    auto resolved = ResolveEditorDefaultScenePath(engine, "save");
    if (resolved.IsErr()) {
        return Result<std::filesystem::path>::Err(std::move(resolved).TakeError());
    }
    return Result<std::filesystem::path>::Ok(std::move(resolved).Unwrap().physicalPath);
}

auto ResolveEditorDefaultSceneLoadPath(const app::EngineContext& engine)
    -> Result<EditorDefaultSceneLoadPath> {
    auto resolved = ResolveEditorDefaultScenePath(engine, "load");
    if (resolved.IsErr()) {
        return Result<EditorDefaultSceneLoadPath>::Err(std::move(resolved).TakeError());
    }
    auto value = std::move(resolved).Unwrap();
    return Result<EditorDefaultSceneLoadPath>::Ok(EditorDefaultSceneLoadPath{
        .path = std::move(value.physicalPath), .exists = engine.vfs->Exists(value.virtualPath)});
}

auto ResolveEditorSettingsPath() -> Result<std::filesystem::path> {
    auto base = ResolveUserConfigBase();
    if (base.IsErr()) {
        return Result<std::filesystem::path>::Err(std::move(base).TakeError());
    }
    // <UserConfig>/Duct/Editor/editor_settings.toml  (matches editor_settings.h §2.4).
    return Result<std::filesystem::path>::Ok(std::move(base).Unwrap() / "Duct" / "Editor" /
                                             "editor_settings.toml");
}

auto ResolveEditorGlobalLayoutPath() -> Result<std::filesystem::path> {
    auto base = ResolveUserConfigBase();
    if (base.IsErr()) {
        return Result<std::filesystem::path>::Err(std::move(base).TakeError());
    }
    return Result<std::filesystem::path>::Ok(std::move(base).Unwrap() / "Duct" / "Editor" /
                                             "layout.ini");
}

auto ResolveEditorGlobalWorkspaceLayoutPath() -> Result<std::filesystem::path> {
    auto base = ResolveUserConfigBase();
    if (base.IsErr()) {
        return Result<std::filesystem::path>::Err(std::move(base).TakeError());
    }
    return Result<std::filesystem::path>::Ok(std::move(base).Unwrap() / "Duct" / "Editor" /
                                             "workspace_layout.duct");
}

auto ResolveEditorRecentProjectsPath() -> Result<std::filesystem::path> {
    auto base = ResolveUserConfigBase();
    if (base.IsErr()) {
        return Result<std::filesystem::path>::Err(std::move(base).TakeError());
    }
    return Result<std::filesystem::path>::Ok(std::move(base).Unwrap() / "Duct" / "Editor" /
                                             "recent_projects.toml");
}

auto ResolveEditorUserProjectConfigDir(core::ProjectId projectId) -> Result<std::filesystem::path> {
    if (projectId.IsNull()) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidData, "Cannot resolve project editor config dir for null ProjectId",
            duct::ErrorSubsystem::Editor);
    }
    auto base = ResolveUserConfigBase();
    if (base.IsErr()) {
        return Result<std::filesystem::path>::Err(std::move(base).TakeError());
    }
    return Result<std::filesystem::path>::Ok(std::move(base).Unwrap() / "Duct" / "Editor" /
                                             "projects" / core::FormatGuid(projectId));
}

auto ResolveEditorUserProjectLayoutPath(core::ProjectId projectId)
    -> Result<std::filesystem::path> {
    auto projectDir = ResolveEditorUserProjectConfigDir(projectId);
    if (projectDir.IsErr()) {
        return Result<std::filesystem::path>::Err(std::move(projectDir).TakeError());
    }
    return Result<std::filesystem::path>::Ok(std::move(projectDir).Unwrap() / "layout.ini");
}

auto ResolveEditorUserProjectWorkspaceLayoutPath(core::ProjectId projectId)
    -> Result<std::filesystem::path> {
    auto projectDir = ResolveEditorUserProjectConfigDir(projectId);
    if (projectDir.IsErr()) {
        return Result<std::filesystem::path>::Err(std::move(projectDir).TakeError());
    }
    return Result<std::filesystem::path>::Ok(std::move(projectDir).Unwrap() /
                                             "workspace_layout.duct");
}

auto ResolveEditorProjectRecommendedLayoutPath(const config::Project& project)
    -> Result<std::filesystem::path> {
    if (project.projectRoot.empty()) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath,
            "Cannot resolve project-recommended layout path without project root",
            duct::ErrorSubsystem::Editor);
    }
    return Result<std::filesystem::path>::Ok(project.projectRoot / ".duct" / "editor" /
                                             "default_layout.ini");
}

} // namespace duct::editor
