#include "editor_scene_binding.h"
#include "editor_scene_file_io.h"

#include "editor-app/app/bootstrap/editor_project_paths.h"

#include "engine/application/engine_context.h"
#include "engine/core/config/project_config.h"
#include "engine/core/error/error_code.h"
#include "engine/core/io/vfs.h"
#include "engine/ecs/world.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"

#include <string>

namespace duct::editor {

namespace {

auto RequireEmptyWorld(scene::World& sceneWorld, const char* operation) -> Result<void> {
    if (sceneWorld.GetWorld().GetEntityCount() != 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(operation) + " requires an empty world",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace

auto OpenProjectDefaultScene(app::EngineContext& engine, const scene::Serializer& serializer,
                             SceneBinding& binding) -> Result<scene::LoadReport> {
    if (engine.project == nullptr) {
        return Result<scene::LoadReport>::Err(ErrorCode::InvalidData,
                                              "Project is required to open default scene",
                                              duct::ErrorSubsystem::Editor);
    }
    if (engine.vfs == nullptr) {
        return Result<scene::LoadReport>::Err(ErrorCode::InvalidData,
                                              "VFS is required to open project default scene",
                                              duct::ErrorSubsystem::Editor);
    }
    if (engine.sceneWorld == nullptr) {
        return Result<scene::LoadReport>::Err(
            ErrorCode::InvalidData, "SceneWorld is required to open project default scene",
            duct::ErrorSubsystem::Editor);
    }
    if (auto empty = RequireEmptyWorld(*engine.sceneWorld, "OpenProjectDefaultScene");
        empty.IsErr()) {
        return Result<scene::LoadReport>::Err(std::move(empty).TakeError());
    }

    auto loadPath = ResolveDefaultSceneLoadPath(engine);
    if (loadPath.IsErr()) {
        return Result<scene::LoadReport>::Err(std::move(loadPath).TakeError());
    }

    binding = SceneBinding{};
    binding.scenePath = loadPath.Unwrap().path;

    if (loadPath.Unwrap().exists) {
        const std::string virtualPath = "/project/" + engine.project->defaultScene.generic_string();
        auto bytes = engine.vfs->ReadBinary(virtualPath, kMaxSceneFileBytes);
        if (bytes.IsErr()) {
            return Result<scene::LoadReport>::Err(std::move(bytes).TakeError());
        }

        auto load = serializer.LoadForEditing(*engine.sceneWorld, bytes.Unwrap());
        if (load.IsErr()) {
            return Result<scene::LoadReport>::Err(std::move(load).TakeError());
        }

        binding.loadedFromDisk = true;
        binding.requiresInitialSave = false;
        return Result<scene::LoadReport>::Ok(std::move(load).Unwrap());
    }

    binding.loadedFromDisk = false;
    binding.requiresInitialSave = true;
    return Result<scene::LoadReport>::Ok(scene::LoadReport{});
}

auto OpenStartupScene(app::EngineContext& engine, const scene::Serializer& serializer,
                      SceneBinding& binding) -> Result<scene::LoadReport> {
    if (engine.sceneWorld == nullptr) {
        return Result<scene::LoadReport>::Err(ErrorCode::InvalidData,
                                              "SceneWorld is required to open editor startup scene",
                                              duct::ErrorSubsystem::Editor);
    }

    if (engine.project != nullptr) {
        return OpenProjectDefaultScene(engine, serializer, binding);
    }

    if (auto empty = RequireEmptyWorld(*engine.sceneWorld, "OpenEditorStartupScene");
        empty.IsErr()) {
        return Result<scene::LoadReport>::Err(std::move(empty).TakeError());
    }

    // No-project startup is an intended editor mode, not a failed project-open
    // fallback. Keep the world truly empty and leave Save without a target.
    binding = SceneBinding{};
    return Result<scene::LoadReport>::Ok(scene::LoadReport{});
}

auto CanSaveScene(const app::EngineContext& engine, const SceneBinding& binding) noexcept -> bool {
    return engine.project != nullptr && engine.vfs != nullptr && !binding.scenePath.empty();
}

} // namespace duct::editor
