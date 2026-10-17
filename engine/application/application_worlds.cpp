#include "engine/application/application_worlds.h"
#include "engine/core/profiler/profiler.h"

#include "engine/application/render_path.h"
#include "engine/camera/camera_component.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/scene_renderer/render_scene_source.h"
#include "engine/scene/components/viewport.h"

#include <utility>

namespace duct::app {

WorldRuntime::WorldRuntime()
    : sceneWorld(world), computeWorldTransforms(world), cameraSystem(world),
      velocityIntegrator(world), simulationDomain(world) {}

auto WorldRuntime::Initialize() -> Result<void> {
    DUCT_TRY(sceneWorld.InitializeSnapshotCodecs());
    DUCT_TRY(camera::RegisterSceneSnapshot(sceneWorld));
    (void)simulationDomain.RegisterSystem(ecs::Stage::Update, velocityIntegrator);
    return simulationDomain.Build();
}

auto ApplicationWorlds::RequestPlaySession(PlaySessionAction action) -> Result<void> {
    if (pendingPlayRequest) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "A Play session request is already pending",
                                 ErrorSubsystem::Application);
    }
    switch (action) {
    case PlaySessionAction::Start:
        if (playSession) {
            return Result<void>::Err(ErrorCode::InvalidState, "A Play session already exists",
                                     ErrorSubsystem::Application);
        }
        break;
    case PlaySessionAction::Stop:
        if (!playSession) {
            return Result<void>::Err(ErrorCode::InvalidState, "No Play session exists",
                                     ErrorSubsystem::Application);
        }
        break;
    default:
        return Result<void>::Err(ErrorCode::InvalidData, "Play session action is invalid",
                                 ErrorSubsystem::Application);
    }
    pendingPlayRequest = action;
    return Result<void>::Ok();
}

auto ApplicationWorlds::ApplyPlaySessionRequest(IRenderPath* renderPath) -> Result<void> {
    const auto request = std::exchange(pendingPlayRequest, std::nullopt);
    if (!request) {
        return Result<void>::Ok();
    }
    if (*request == PlaySessionAction::Start) {
        auto session = std::make_unique<PlaySession>();
        DUCT_TRY(session->runtime.Initialize());
        DUCT_TRY(mainWorld.sceneWorld.CloneTo(session->runtime.sceneWorld), "Cloning Play world");
        const auto viewport = mainWorld.world.GetSingleton<scene::Viewport>();
        if (viewport.IsOk()) {
            session->runtime.world.SetSingleton<scene::Viewport>(viewport.Unwrap().get());
        }
        if (renderPath) {
            DUCT_TRY_ASSIGN(auto id,
                            renderPath->AttachWorld(
                                {.world = &session->runtime.world,
                                 .sceneWorld = &session->runtime.sceneWorld,
                                 .computeWorldTransforms = &session->runtime.computeWorldTransforms,
                                 .cameraSystem = &session->runtime.cameraSystem}),
                            "Attaching Play world");
            session->renderWorldId = id;
        }
        playSession = std::move(session);
        return Result<void>::Ok();
    }
    if (playSession->renderWorldId) {
        DUCT_TRY(renderPath->DetachWorld(*playSession->renderWorldId), "Detaching Play world");
    }
    playSession.reset();
    return Result<void>::Ok();
}

auto ApplicationWorlds::StepSimulation(float fixedDeltaSeconds, std::uint64_t tick)
    -> Result<void> {
    DUCT_PROFILE_SCOPE("Step simulation", duct::profiler::Owner::Scene);
    if (playSession) {
        return playSession->runtime.simulationDomain.Step(fixedDeltaSeconds, tick);
    }
    if (simulateMainWorld) {
        return mainWorld.simulationDomain.Step(fixedDeltaSeconds, tick);
    }
    return Result<void>::Ok();
}

auto ApplicationWorlds::PlayWorld() const -> std::optional<PlayWorldView> {
    if (!playSession) {
        return std::nullopt;
    }
    return PlayWorldView{std::cref(playSession->runtime.sceneWorld), playSession->renderWorldId};
}

auto ApplicationWorlds::TakePlaySessionError() -> std::optional<Error> {
    return std::exchange(playSessionError, std::nullopt);
}

} // namespace duct::app
