#include "runtime_project_scene.h"

#include "engine/application/engine_context.h"
#include "engine/camera/camera_component.h"
#include "engine/camera/camera_system.h"
#include "engine/core/config/engine_config.h"
#include "engine/core/config/project_config.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/io/vfs.h"
#include "engine/core/math/constants.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/resource/resource_load_request.h"
#include "engine/resource/resource_types/environment_resource.h"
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

#include <string>
#include <type_traits>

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
    for (const auto& entry : manifest.assets) {
        const std::string payload = "/project/" + entry.path;
        if (!engine.vfs->Exists(payload)) {
            return Result<void>::Err(ErrorCode::FileNotFound,
                                     "Runtime dev manifest payload is unavailable: " + payload +
                                         " (asset " + core::FormatGuid(entry.assetId) + ")",
                                     ErrorSubsystem::Application);
        }
    }
    DUCT_TRY_ASSIGN([[maybe_unused]] auto mounted,
                    resource::MountAssetManifest(manifest, *engine.assetRegistry, {"/project"}),
                    "Mounting runtime dev manifest " + virtualPath);
    return Result<void>::Ok();
}

auto LoadSceneResources(app::EngineContext& engine) -> Result<void> {
    // The standalone world stays mounted until Application destroys this registry. Load on the
    // startup thread once, before SceneRenderer's find-loaded extraction path.
    const auto load = [&]<typename T>(const resource::Ref<T>& ref) -> Result<resource::Handle<T>> {
        if (ref.IsNull())
            return Result<resource::Handle<T>>::Ok({});
        DUCT_TRY_ASSIGN(auto handle,
                        resource::LoadResourceNow<T>(*engine.resourceRegistry,
                                                     *engine.assetRegistry,
                                                     resource::LoadRequest::For<T>(ref.assetId)),
                        "Loading runtime scene asset " + core::FormatGuid(ref.assetId));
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
                DUCT_TRY_ASSIGN([[maybe_unused]] auto texture, load(slot.binding->texture));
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
    return status;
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
