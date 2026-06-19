#include "editor_project_paths.h"

#include "engine/application/engine_context.h"
#include "engine/core/config/project_config.h"
#include "engine/core/error/error_code.h"
#include "engine/core/io/vfs.h"

#include <string>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

struct ResolvedDefaultScenePath {
    std::string virtualPath;
    std::filesystem::path physicalPath;
};

auto ResolveEditorDefaultScenePath(const app::EngineContext& engine, std::string_view operation)
    -> Result<ResolvedDefaultScenePath> {
    if (engine.project == nullptr) {
        return Result<ResolvedDefaultScenePath>::Err(
            ErrorCode::InvalidData, "Project is required to " + std::string(operation) + " scene");
    }
    if (engine.vfs == nullptr) {
        return Result<ResolvedDefaultScenePath>::Err(
            ErrorCode::InvalidData, "VFS is required to resolve project scene path");
    }

    const std::string virtualPath = "/project/" + engine.project->defaultScene.generic_string();
    auto vfsPath = engine.vfs->Resolve(virtualPath);
    if (vfsPath.IsErr()) {
        return Result<ResolvedDefaultScenePath>::Err(vfsPath.GetError(),
                                                     "Project scene VFS resolve failed: " +
                                                         std::string(vfsPath.GetMessage()));
    }

    auto projectPath = config::ResolveProjectDefaultScenePath(*engine.project);
    if (projectPath.IsErr()) {
        return Result<ResolvedDefaultScenePath>::Err(projectPath.GetError(),
                                                     std::string(projectPath.GetMessage()));
    }

    const auto vfsResolved = vfsPath.Unwrap().lexically_normal();
    const auto projectResolved = projectPath.Unwrap().lexically_normal();
    if (vfsResolved != projectResolved) {
        return Result<ResolvedDefaultScenePath>::Err(
            ErrorCode::InvalidPath,
            "Project VFS mount does not match project content root for default scene");
    }

    return Result<ResolvedDefaultScenePath>::Ok(
        ResolvedDefaultScenePath{.virtualPath = virtualPath, .physicalPath = projectResolved});
}

} // namespace

auto ResolveEditorDefaultSceneSavePath(const app::EngineContext& engine)
    -> Result<std::filesystem::path> {
    auto resolved = ResolveEditorDefaultScenePath(engine, "save");
    if (resolved.IsErr()) {
        return Result<std::filesystem::path>::Err(resolved.GetError(),
                                                  std::string(resolved.GetMessage()));
    }
    return Result<std::filesystem::path>::Ok(std::move(resolved).Unwrap().physicalPath);
}

auto ResolveEditorDefaultSceneLoadPath(const app::EngineContext& engine)
    -> Result<EditorDefaultSceneLoadPath> {
    auto resolved = ResolveEditorDefaultScenePath(engine, "load");
    if (resolved.IsErr()) {
        return Result<EditorDefaultSceneLoadPath>::Err(resolved.GetError(),
                                                       std::string(resolved.GetMessage()));
    }
    auto value = std::move(resolved).Unwrap();
    return Result<EditorDefaultSceneLoadPath>::Ok(EditorDefaultSceneLoadPath{
        .path = std::move(value.physicalPath), .exists = engine.vfs->Exists(value.virtualPath)});
}

} // namespace duct::editor
