#include "render_camera_system.h"
#include "engine/core/log/log.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/camera_view.h"
#include "render_camera.h"

#include <utility>

namespace duct::scene_renderer {

static constexpr log::Category kLogCategory{"RenderCameraSystem"};

RenderCameraSystem::RenderCameraSystem(duct::ecs::World& world) : duct::ecs::System(world) {}

auto RenderCameraSystem::DeclareAccess() const -> duct::ecs::SystemAccess {
    // Converts the scene camera view resource into renderer-facing view data.
    return duct::ecs::SystemAccess{}
        .ReadsResource<duct::scene::CameraView>()
        .WritesResource<RenderViewData>();
}

void RenderCameraSystem::OnUpdate() {
    // Read the shared scene camera snapshot written by the active camera stage.
    auto sceneViewResult = world_.GetSingleton<duct::scene::CameraView>();
    if (sceneViewResult.IsErr()) {
        DUCT_LOG_DEBUG(kLogCategory,
                       "No SceneCameraView singleton, using default identity view data");
        world_.SetSingleton<RenderViewData>(RenderViewData{});
        return;
    }

    const auto& sceneView = sceneViewResult.Unwrap().get();

    // Convert SceneCameraView to RenderViewData.
    RenderViewData viewData;
    viewData.hasActiveCamera = sceneView.hasActiveCamera;
    viewData.viewMatrix = sceneView.viewMatrix;
    viewData.projectionMatrix = sceneView.projectionMatrix;
    viewData.viewProjectionMatrix = sceneView.viewProjectionMatrix;
    viewData.cameraPosition = sceneView.cameraPosition;
    viewData.cameraEntity = sceneView.cameraEntity;

    world_.SetSingleton<RenderViewData>(std::move(viewData));
}

} // namespace duct::scene_renderer
