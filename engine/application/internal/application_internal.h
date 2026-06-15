#pragma once

// Internal header shared between application.cpp and game_loop.cpp.
// NOT part of the public API.

#include "engine/application/application.h"

#include "engine/application/engine_context.h"
#include "engine/application/render_path.h"
#include "engine/camera/camera_system.h"
#include "engine/core/config/engine_config.h"
#include "engine/core/error/result.h"
#include "engine/core/io/vfs.h"
#include "engine/ecs/world.h"
#include "engine/ecs/scheduler.h"
#include "engine/scene/systems/velocity_integrator.h"
#include "engine/jobs/job_system.h"
#include "engine/platform/event.h"
#include "engine/platform/input.h"
#include "engine/platform/platform.h"
#include "engine/platform/timer.h"
#include "engine/platform/window.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"

#include <memory>
#include <string>

namespace duct::app {

struct ApplicationRuntimeState {
    jobs::JobSystem jobSystem; // Destroyed last, after services that may submit jobs.

    io::VFS vfs;
    resource::AssetRegistry assetRegistry;
    std::unique_ptr<resource::ResourceRegistry> resourceRegistry;

    ecs::World world;
    std::unique_ptr<scene::SceneWorld> sceneWorld;
    std::unique_ptr<scene::ComputeWorldTransforms> computeWorldTransforms;
    std::unique_ptr<camera::CameraSystem> cameraSystem;

    // Simulation execution domain: fixed-timestep scheduler + its systems.
    // Distinct from the render-domain scheduler owned by the active render path.
    // PILOT SEAM: VelocityIntegrator is the first built-in simulation system and
    // is hardcoded here only to prove the domain. Do NOT keep adding systems to
    // this struct — future physics/gameplay/replication systems register through
    // a SimulationDomain/SimulationSystemRegistrar (separate plan). See Task 5.
    std::unique_ptr<scene::VelocityIntegrator> velocityIntegrator;
    std::unique_ptr<ecs::Scheduler> simulationScheduler;

    std::unique_ptr<gpu::GPUResourceBridge> gpuBridge;
};

struct Application::Impl {
    Impl(config::EngineConfig config, platform::Platform platform, platform::Window window,
         std::unique_ptr<rhi::RHIDevice> rhiDevice,
         std::unique_ptr<ApplicationRuntimeState> runtimeState,
         std::unique_ptr<IRenderPath> renderPath);

    [[nodiscard]] auto BuildEngineContext() -> EngineContext;

    config::EngineConfig config_;
    platform::Platform platform_;
    platform::Window window_;
    platform::Input input_;
    platform::Timer timer_;
    std::unique_ptr<rhi::RHIDevice> rhiDevice_;
    std::unique_ptr<ApplicationRuntimeState> runtimeState_;
    std::unique_ptr<IRenderPath> renderPath_;
    bool shouldQuit_ = false;
};

} // namespace duct::app
