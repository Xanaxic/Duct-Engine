#pragma once

#include "engine/application/cpu_scope_timing.h"
#include "engine/application/frame_timing.h"
#include "engine/application/gpu_frame_timing.h"
#include "engine/core/error/result.h"
#include "engine/platform/window_id.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/rhi/rhi_handles.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string_view>

namespace duct::camera {
class CameraSystem;
} // namespace duct::camera

namespace duct::ecs {
class World;
} // namespace duct::ecs

namespace duct::gpu_runtime {
class Runtime;
} // namespace duct::gpu_runtime

namespace duct::io {
class VFS;
} // namespace duct::io

namespace duct::platform {
class Platform;
class Window;
class Input;
} // namespace duct::platform

namespace duct::resource {
class AssetRegistry;
class MaterialTextureReader;
class Registry;
} // namespace duct::resource

namespace duct::rhi {
class Device;
} // namespace duct::rhi

namespace duct::scene {
class ComputeWorldTransforms;
class World;
} // namespace duct::scene

namespace duct::jobs {
class JobSystem;
} // namespace duct::jobs

namespace duct::config {
struct Project;
} // namespace duct::config

namespace duct::app::memory_sampling {
class Sampler;
} // namespace duct::app::memory_sampling

namespace duct::app {

enum class PlaySessionAction : std::uint8_t {
    Start,
    Stop,
};

struct PlayWorldView {
    std::reference_wrapper<const scene::World> sceneWorld;
    std::optional<render::WorldId> renderWorldId;
};

class IApplicationControl {
  public:
    virtual ~IApplicationControl() = default;
    virtual void RequestQuit() = 0;
    [[nodiscard]] virtual auto RequestPlaySession(PlaySessionAction action) -> Result<void> = 0;
    [[nodiscard]] virtual auto TakePlaySessionError() -> std::optional<Error> = 0;
    // Synchronous capture teardown. Releases held keys/buttons and modifiers in the Application's
    // Input snapshot; it does not change the Play session or own product capture state.
    virtual void ReleaseGameInput() noexcept = 0;
    [[nodiscard]] virtual auto GetFrameTiming() const noexcept -> std::optional<FrameTiming> = 0;
    [[nodiscard]] virtual auto GetGpuFrameTiming() const noexcept -> const GpuFrameTiming& = 0;
    [[nodiscard]] virtual auto GetCpuScopeTiming() const noexcept
        -> std::optional<CpuScopeFrameTiming> = 0;
    virtual void SetCpuScopeRecordingEnabled(bool enabled) noexcept = 0;
};

// Non-owning view over application-owned engine services used by render paths.
// Application::Impl owns the pointed-to objects and tears paths down first.
struct EngineContext {
    IApplicationControl* applicationControl = nullptr;
    platform::Platform* platform = nullptr;
    platform::Window* window = nullptr;
    platform::WindowId primaryWindowId{};
    std::string_view windowTitle;
    const platform::Input* input = nullptr; // per-frame input snapshot (game loop owned)
    rhi::Device* rhiDevice = nullptr;
    rhi::PresentationTargetHandle primaryPresentationTarget{};

    io::VFS* vfs = nullptr;
    resource::AssetRegistry* assetRegistry = nullptr;
    resource::Registry* resourceRegistry = nullptr;
    const config::Project* project = nullptr;

    ecs::World* world = nullptr;
    scene::World* sceneWorld = nullptr;
    scene::ComputeWorldTransforms* computeWorldTransforms = nullptr;
    camera::CameraSystem* cameraSystem = nullptr;
    // This frame only. A successful Stop invalidates the previous frame's borrow.
    std::optional<PlayWorldView> playWorld{};

    gpu_runtime::Runtime* gpuRuntime = nullptr;
    jobs::JobSystem* jobSystem = nullptr;
    resource::MaterialTextureReader* materialTextureReader = nullptr;

    // Opt-in bounded memory observation owned by Application. Sampling owners submit value copies
    // on the thread they already own; render paths must not cache this pointer or any sample.
    memory_sampling::Sampler* memorySampler = nullptr;
    float renderDeltaSeconds = 0.0F; // Raw wall-clock interval, independent of simulation scaling.
    bool recordsFrameQueueBatches = false;
};

auto ValidateRenderDeviceContext(const EngineContext& context) -> Result<void>;
auto ValidateRenderingContext(const EngineContext& context) -> Result<void>;

} // namespace duct::app
