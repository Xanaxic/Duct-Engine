#include "editor_scene_binding.h"

#include "editor_project_paths.h"

#include "engine/application/engine_context.h"
#include "engine/core/config/project_config.h"
#include "engine/core/error/error_code.h"
#include "engine/core/identity/entity_handle.h"
#include "engine/core/io/vfs.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/light.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"

#include <string>
#include <vector>

namespace duct::editor {

namespace {

auto RequireEmptyWorld(scene::SceneWorld& sceneWorld, const char* operation) -> Result<void> {
    if (sceneWorld.GetWorld().GetEntityCount() != 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(operation) + " requires an empty world");
    }
    return Result<void>::Ok();
}

void RollBackCreatedEntities(scene::SceneWorld& sceneWorld,
                             std::vector<ecs::EntityHandle>& created) noexcept {
    for (auto it = created.rbegin(); it != created.rend(); ++it) {
        (void)sceneWorld.DestroyEntity(*it);
    }
    created.clear();
}

} // namespace

auto BuildMinimalScene(scene::SceneWorld& sceneWorld) -> Result<void> {
    if (auto empty = RequireEmptyWorld(sceneWorld, "BuildMinimalScene"); empty.IsErr()) {
        return empty;
    }

    std::vector<ecs::EntityHandle> created;

    auto rootResult = sceneWorld.CreateEntity();
    if (rootResult.IsErr()) {
        return Result<void>::Err(rootResult.GetError(), std::string(rootResult.GetMessage()));
    }
    const auto root = rootResult.Unwrap();
    created.push_back(root);

    if (auto nameResult = sceneWorld.SetName(root, "Root"); nameResult.IsErr()) {
        RollBackCreatedEntities(sceneWorld, created);
        return Result<void>::Err(nameResult.GetError(), std::string(nameResult.GetMessage()));
    }

    auto lightResult = sceneWorld.CreateEntity();
    if (lightResult.IsErr()) {
        RollBackCreatedEntities(sceneWorld, created);
        return Result<void>::Err(lightResult.GetError(), std::string(lightResult.GetMessage()));
    }
    const auto light = lightResult.Unwrap();
    created.push_back(light);

    auto addLight = sceneWorld.GetWorld().AddComponent<scene::DirectionalLight>(light);
    if (addLight.IsErr()) {
        RollBackCreatedEntities(sceneWorld, created);
        return Result<void>::Err(addLight.GetError(), std::string(addLight.GetMessage()));
    }

    return Result<void>::Ok();
}

auto OpenProjectDefaultScene(app::EngineContext& engine, const scene::SceneSerializer& serializer,
                             EditorSceneBinding& binding) -> Result<void> {
    if (engine.project == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Project is required to open default scene");
    }
    if (engine.vfs == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VFS is required to open project default scene");
    }
    if (engine.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SceneWorld is required to open project default scene");
    }
    if (auto empty = RequireEmptyWorld(*engine.sceneWorld, "OpenProjectDefaultScene");
        empty.IsErr()) {
        return empty;
    }

    auto loadPath = ResolveEditorDefaultSceneLoadPath(engine);
    if (loadPath.IsErr()) {
        return Result<void>::Err(loadPath.GetError(), std::string(loadPath.GetMessage()));
    }

    binding = EditorSceneBinding{};
    binding.scenePath = loadPath.Unwrap().path;

    if (loadPath.Unwrap().exists) {
        const std::string virtualPath = "/project/" + engine.project->defaultScene.generic_string();
        auto bytes = engine.vfs->ReadBinary(virtualPath);
        if (bytes.IsErr()) {
            return Result<void>::Err(bytes.GetError(), std::string(bytes.GetMessage()));
        }

        auto load = serializer.Load(*engine.sceneWorld, bytes.Unwrap());
        if (load.IsErr()) {
            return Result<void>::Err(load.GetError(), std::string(load.GetMessage()));
        }

        binding.loadedFromDisk = true;
        binding.requiresInitialSave = false;
        return Result<void>::Ok();
    }

    auto build = BuildMinimalScene(*engine.sceneWorld);
    if (build.IsErr()) {
        return build;
    }

    binding.loadedFromDisk = false;
    binding.requiresInitialSave = true;
    return Result<void>::Ok();
}

auto OpenEditorStartupScene(app::EngineContext& engine, const scene::SceneSerializer& serializer,
                            EditorSceneBinding& binding) -> Result<void> {
    if (engine.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SceneWorld is required to open editor startup scene");
    }

    if (engine.project != nullptr) {
        return OpenProjectDefaultScene(engine, serializer, binding);
    }

    if (auto empty = RequireEmptyWorld(*engine.sceneWorld, "OpenEditorStartupScene");
        empty.IsErr()) {
        return empty;
    }

    // No-project startup is an intended editor mode, not a failed project-open
    // fallback. Keep the world truly empty and leave Save without a target.
    binding = EditorSceneBinding{};
    return Result<void>::Ok();
}

auto CanSaveEditorScene(const app::EngineContext& engine,
                        const EditorSceneBinding& binding) noexcept -> bool {
    return engine.project != nullptr && engine.vfs != nullptr && !binding.scenePath.empty();
}

} // namespace duct::editor
