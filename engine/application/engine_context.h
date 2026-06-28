#pragma once

#include "engine/core/error/result.h"

namespace duct::camera {
class CameraSystem;
} // namespace duct::camera

namespace duct::ecs {
class World;
} // namespace duct::ecs

namespace duct::gpu_runtime {
class GpuRuntime;
} // namespace duct::gpu_runtime

namespace duct::io {
class VFS;
} // namespace duct::io

namespace duct::platform {
class Window;
class Input;
} // namespace duct::platform

namespace duct::resource {
class AssetRegistry;
class ResourceRegistry;
} // namespace duct::resource

namespace duct::rhi {
class RHIDevice;
} // namespace duct::rhi

namespace duct::scene {
class ComputeWorldTransforms;
class SceneWorld;
} // namespace duct::scene

namespace duct::jobs {
class JobSystem;
} // namespace duct::jobs

namespace duct::config {
struct Project;
} // namespace duct::config

namespace duct::app {

class IApplicationControl {
  public:
    virtual ~IApplicationControl() = default;
    virtual void RequestQuit() = 0;
};

// Non-owning view over application-owned engine services used by render paths.
// Application::Impl owns the pointed-to objects and tears paths down first.
struct EngineContext {
    IApplicationControl* applicationControl = nullptr;
    platform::Window* window = nullptr;
    const platform::Input* input = nullptr; // per-frame input snapshot (game loop owned)
    rhi::RHIDevice* rhiDevice = nullptr;

    io::VFS* vfs = nullptr;
    resource::AssetRegistry* assetRegistry = nullptr;
    resource::ResourceRegistry* resourceRegistry = nullptr;
    const config::Project* project = nullptr;

    ecs::World* world = nullptr;
    scene::SceneWorld* sceneWorld = nullptr;
    scene::ComputeWorldTransforms* computeWorldTransforms = nullptr;
    camera::CameraSystem* cameraSystem = nullptr;

    gpu_runtime::GpuRuntime* gpuRuntime = nullptr;
    jobs::JobSystem* jobSystem = nullptr;
};

auto ValidateRenderDeviceContext(const EngineContext& context) -> Result<void>;
auto ValidateRenderingContext(const EngineContext& context) -> Result<void>;

} // namespace duct::app
