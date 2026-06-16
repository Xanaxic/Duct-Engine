#include "editor_project_paths.h"

#include "engine/application/engine_context.h"
#include "engine/core/config/project_config.h"
#include "engine/core/error/error_code.h"
#include "engine/core/io/vfs.h"

namespace duct::editor {

auto ResolveEditorDefaultSceneSavePath(const app::EngineContext& engine)
    -> Result<std::filesystem::path> {
    if (engine.project == nullptr) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidData,
                                                  "Project is required to save scene");
    }
    if (engine.vfs == nullptr) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidData,
                                                  "VFS is required to resolve project scene path");
    }

    const std::string virtualPath = "/project/" + engine.project->defaultScene.generic_string();
    auto vfsPath = engine.vfs->Resolve(virtualPath);
    if (vfsPath.IsErr()) {
        return Result<std::filesystem::path>::Err(vfsPath.GetError(),
                                                  "Project scene VFS resolve failed: " +
                                                      std::string(vfsPath.GetMessage()));
    }

    auto projectPath = config::ResolveProjectDefaultScenePath(*engine.project);
    if (projectPath.IsErr()) {
        return Result<std::filesystem::path>::Err(projectPath.GetError(),
                                                  std::string(projectPath.GetMessage()));
    }

    const auto vfsResolved = vfsPath.Unwrap().lexically_normal();
    const auto projectResolved = projectPath.Unwrap().lexically_normal();
    if (vfsResolved != projectResolved) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath,
            "Project VFS mount does not match project content root for default scene");
    }

    return Result<std::filesystem::path>::Ok(projectResolved);
}

} // namespace duct::editor
