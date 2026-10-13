#pragma once

#include "engine/application/engine_context.h"
#include "engine/camera/camera_system.h"
#include "engine/ecs/simulation_domain.h"
#include "engine/ecs/world.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/scene/systems/velocity_integrator.h"

#include <memory>
#include <optional>

namespace duct::app {

class IRenderPath;

struct WorldRuntime {
    WorldRuntime();
    [[nodiscard]] auto Initialize() -> Result<void>;

    ecs::World world;
    scene::World sceneWorld;
    scene::ComputeWorldTransforms computeWorldTransforms;
    camera::CameraSystem cameraSystem;
    scene::VelocityIntegrator velocityIntegrator;
    ecs::SimulationDomain simulationDomain;
};

// Application's world/session owner, independent of native window and GPU initialization.
struct ApplicationWorlds {
    struct PlaySession {
        WorldRuntime runtime;
        std::optional<render::WorldId> renderWorldId;
    };

    [[nodiscard]] auto RequestPlaySession(PlaySessionAction action) -> Result<void>;
    [[nodiscard]] auto ApplyPlaySessionRequest(IRenderPath* renderPath) -> Result<void>;
    [[nodiscard]] auto StepSimulation(float fixedDeltaSeconds, std::uint64_t tick) -> Result<void>;
    [[nodiscard]] auto PlayWorld() const -> std::optional<PlayWorldView>;
    [[nodiscard]] auto TakePlaySessionError() -> std::optional<Error>;

    WorldRuntime mainWorld;
    std::unique_ptr<PlaySession> playSession;
    std::optional<PlaySessionAction> pendingPlayRequest;
    std::optional<Error> playSessionError;
    bool simulateMainWorld = true;
};

} // namespace duct::app
