#include "runtime_project_scene.h"

#include "engine/application/engine_context.h"
#include "engine/camera/camera_component.h"
#include "engine/camera/camera_system.h"
#include "engine/core/config/engine_config.h"
#include "engine/core/config/project_config.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/core/math/constants.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/rendering/scene_renderer/scene_lightmap_mount.h"
#include "engine/resource/material_texture_source.h"
#include "engine/resource/resource_load_request.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/lightmap_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/reflection_probe_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/camera_view.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "tools/asset_manifest_io/asset_manifest_json.h"

#include <functional>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

namespace duct::runtime {
namespace {

// Match the project scene read limit used at the editor entry.
constexpr std::size_t kMaxSceneBytes = 512U * 1024U * 1024U;

auto MountProjectManifest(app::EngineContext& engine, const std::string& path) -> Result<void> {
    if (!path.ends_with(".ductmanifest")) {
        return Result<void>::Err(
            ErrorCode::InvalidPath,
            "runtime.asset_manifest must name a content-relative .ductmanifest",
            ErrorSubsystem::Application);
    }
    DUCT_TRY_ASSIGN([[maybe_unused]] auto physicalPath,
                    config::ResolveContentPath(*engine.project, path),
                    "Runtime dev manifest " + path);
    const std::string virtualPath = "/project/" + path;
    DUCT_TRY_ASSIGN(auto bytes, engine.vfs->ReadBinary(virtualPath),
                    "Reading runtime dev manifest " + virtualPath);
    DUCT_TRY_ASSIGN(auto manifest, asset_manifest_io::ParseManifestFromJson(bytes),
                    "Parsing runtime dev manifest " + virtualPath);
    // Published revisions include the registered VFS locator. Project artifacts must use
    // the same locator as Author even though the dev manifest itself lives under Content.
    const std::string artifactRoot = "project-assets/" + core::FormatGuid(engine.project->id);
    bool projectArtifactsMounted = false;
    for (auto& entry : manifest.assets) {
        if (entry.path.starts_with(".duct/artifacts/")) {
            if (!projectArtifactsMounted) {
                DUCT_TRY(engine.vfs->Mount({"/" + artifactRoot, engine.project->projectRoot}));
                projectArtifactsMounted = true;
            }
            entry.path = artifactRoot + "/" + entry.path;
        } else {
            entry.path = "project/" + entry.path;
        }
        const std::string payload = "/" + entry.path;
        if (entry.kind != resource::asset_kind_ids::kSurfaceLightmap &&
            !engine.vfs->Exists(payload)) {
            return Result<void>::Err(ErrorCode::FileNotFound,
                                     "Runtime dev manifest payload is unavailable: " + payload +
                                         " (asset " + core::FormatGuid(entry.assetId) + ")",
                                     ErrorSubsystem::Application);
        }
    }
    DUCT_TRY_ASSIGN([[maybe_unused]] auto mounted,
                    resource::MountAssetManifest(manifest, *engine.assetRegistry, {"/"}),
                    "Mounting runtime dev manifest " + virtualPath);
    return Result<void>::Ok();
}

// Runtime startup owns ordinary scene references alongside the ECS. The mounted LightmapSet
// separately owns Atlas and exact-generation mesh references and can be shared by cloned worlds.
struct SceneResources {
    ~SceneResources() {
        for (auto& release : releases)
            release();
    }
    std::vector<std::function<void()>> releases;
};

auto LoadSceneResources(app::EngineContext& engine) -> Result<void> {
    auto lease = std::make_unique<SceneResources>();
    const auto load = [&]<typename T>(const resource::Ref<T>& ref) -> Result<resource::Handle<T>> {
        if (ref.IsNull())
            return Result<resource::Handle<T>>::Ok({});
        DUCT_TRY_ASSIGN(auto handle,
                        resource::LoadResourceNow<T>(*engine.resourceRegistry,
                                                     *engine.assetRegistry,
                                                     resource::LoadRequest::For<T>(ref.assetId)),
                        "Loading runtime scene asset " + core::FormatGuid(ref.assetId));
        lease->releases.emplace_back([registry = engine.resourceRegistry, handle] {
            if (auto released = registry->Unload(handle); released.IsErr())
                DUCT_LOG_ERROR_OBJECT(log::Category{"RuntimeProjectScene"}, released.GetError());
        });
        return Result<resource::Handle<T>>::Ok(handle);
    };
    const auto loadMesh = [&](const scene::MeshRenderer& mesh) -> Result<void> {
        DUCT_TRY_ASSIGN([[maybe_unused]] auto geometry, load(mesh.meshRef));
        for (const auto& ref : mesh.materials) {
            if (ref.IsNull())
                continue;
            DUCT_TRY_ASSIGN(auto handle, load(ref));
            DUCT_TRY_ASSIGN(auto material, engine.resourceRegistry->Get(handle));
            for (const auto& slot : material.get().TextureRefs()) {
                const auto asset = slot.binding->texture.assetId;
                if (asset.IsNull())
                    continue;
                DUCT_TRY_ASSIGN(auto texture,
                                resource::AcquireMaterialTexture(*engine.resourceRegistry,
                                                                 *engine.assetRegistry, asset),
                                "Leasing runtime material texture " + core::FormatGuid(asset));
                std::visit(
                    [&](auto handle) {
                        lease->releases.emplace_back([registry = engine.resourceRegistry, handle] {
                            if (auto released = registry->Unload(handle); released.IsErr())
                                DUCT_LOG_ERROR_OBJECT(log::Category{"RuntimeProjectScene"},
                                                      released.GetError());
                        });
                    },
                    texture);
            }
        }
        return Result<void>::Ok();
    };
    Result<void> status = Result<void>::Ok();
    engine.world->ForEachEntityWith<const scene::MeshRenderer>([&](auto, const auto& mesh) {
        if (status.IsOk())
            status = loadMesh(mesh);
    });
    const auto loadRefs =
        [&]<typename Component, typename T>(resource::Ref<T> Component::* member) {
            engine.world->ForEachEntityWith<const Component>([&](auto, const Component& component) {
                if (status.IsErr())
                    return;
                if constexpr (std::is_same_v<Component, scene::EnvironmentComponent>) {
                    if (!component.isActive)
                        return;
                }
                auto loaded = load(component.*member);
                if (loaded.IsErr()) {
                    status = PropagateError(std::move(loaded).TakeError());
                }
            });
        };
    loadRefs(&scene::EnvironmentComponent::environment);
    loadRefs(&scene::IrradianceVolume::irradiance);
    loadRefs(&scene::ReflectionProbe::reflection);
    DUCT_TRY(std::move(status));
    if (const auto id = engine.sceneWorld->GetBakedLightmapAssetId(); !id.IsNull()) {
        const auto mount = [&]() -> Result<void> {
            DUCT_TRY_ASSIGN(auto artifact, engine.assetRegistry->GetRegisteredArtifact(id));
            DUCT_TRY_ASSIGN(auto handle, load(resource::Ref<resource::LightmapResource>{id}));
            DUCT_TRY_ASSIGN(auto lightmap, engine.resourceRegistry->Get(handle));
            DUCT_TRY(
                scene_renderer::MountSceneLightmap(lightmap.get(), artifact, *engine.assetRegistry,
                                                   *engine.resourceRegistry, *engine.sceneWorld)
                    .Map([](auto) {}));
            return Result<void>::Ok();
        };
        if (auto mounted = mount(); mounted.IsErr()) {
            DUCT_TRY(engine.sceneWorld->SetLightmaps(nullptr));
            log::WriteErrorAt(log::Level::Warn, {"RuntimeProjectScene"}, __FILE__, __LINE__,
                              std::move(mounted).TakeError().WithContext(
                                  "Surface lightmap " + core::FormatGuid(id) + " was not mounted"));
        }
    }
    engine.world->SetSingleton<std::unique_ptr<SceneResources>>(std::move(lease));
    return Result<void>::Ok();
}

} // namespace

auto PrepareProjectScene(app::EngineContext& engine, const config::EngineConfig& config)
    -> Result<void> {
    const auto& project = *engine.project;
    const auto& settings = config.runtime;
    DUCT_TRY_ASSIGN(auto path, io::PathToGenericUtf8(project.defaultScene));
    const std::string virtualPath = "/project/" + path;
    const std::string sceneContext = "Runtime default_scene " + virtualPath;

    DUCT_TRY_ASSIGN([[maybe_unused]] auto physicalPath, config::ResolveDefaultScenePath(project),
                    sceneContext);
    DUCT_TRY_ASSIGN(auto sceneBytes, engine.vfs->ReadBinary(virtualPath, kMaxSceneBytes),
                    sceneContext);
    core::TypeRegistry types;
    DUCT_TRY_ASSIGN([[maybe_unused]] auto load,
                    scene::Serializer(types).Load(*engine.sceneWorld, sceneBytes), sceneContext);
    DUCT_TRY(engine.sceneWorld->SetLightmaps(nullptr));

    if (settings.startupCamera.IsNull()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "runtime.startup_camera requires a SceneEntityId",
                                 ErrorSubsystem::Application);
    }
    const auto cameraEntity = engine.sceneWorld->FindBySceneId(settings.startupCamera);
    if (!cameraEntity) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "runtime.startup_camera " +
                                     core::FormatGuid(settings.startupCamera) +
                                     " was not found in " + virtualPath,
                                 ErrorSubsystem::Application);
    }
    if (settings.fovYDegrees <= 0 || settings.fovYDegrees >= 180 ||
        settings.nearPlane <= math::kEpsilon || settings.farPlane <= settings.nearPlane) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "runtime requires 0 < fov_y_degrees < 180 and ordered positive near_plane/far_plane",
            ErrorSubsystem::Application);
    }
    DUCT_TRY_ASSIGN(
        [[maybe_unused]] auto camera,
        engine.world->AddComponent<camera::CameraComponent>(
            *cameraEntity, camera::CameraComponent{.fovY = settings.fovYDegrees * math::kPi / 180,
                                                   .nearPlane = settings.nearPlane,
                                                   .farPlane = settings.farPlane}),
        "Attaching runtime.startup_camera");
    engine.computeWorldTransforms->OnUpdate();
    engine.cameraSystem->OnUpdate();
    DUCT_TRY_ASSIGN(auto view, engine.world->GetSingleton<scene::CameraView>());
    if (!view.get().hasActiveCamera) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "runtime.startup_camera has an invalid world pose in " +
                                     virtualPath,
                                 ErrorSubsystem::Application);
    }
    DUCT_TRY(MountProjectManifest(engine, settings.assetManifest));
    return LoadSceneResources(engine);
}

} // namespace duct::runtime
