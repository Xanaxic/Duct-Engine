#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/render_core/frame_context.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/scene/components/camera_view.h"

#include <cstdint>
#include <memory>
#include <optional>

namespace duct::camera {
class CameraSystem;
} // namespace duct::camera

namespace duct::ecs {
class World;
} // namespace duct::ecs

namespace duct::frame_graph {
class FrameGraph;
} // namespace duct::frame_graph

namespace duct::gpu_runtime {
class GpuRuntime;
} // namespace duct::gpu_runtime

namespace duct::io {
class VFS;
} // namespace duct::io

namespace duct::jobs {
class JobSystem;
} // namespace duct::jobs

namespace duct::platform {
class Window;
} // namespace duct::platform

namespace duct::resource {
class AssetRegistry;
class ResourceRegistry;
} // namespace duct::resource

namespace duct::scene {
class ComputeWorldTransforms;
class SceneWorld;
} // namespace duct::scene

namespace duct::shader {
class ShaderLibrary;
} // namespace duct::shader

namespace duct::render_runtime {

struct RenderRuntimeContext {
    platform::Window* window = nullptr;
    rhi::RHIDevice* rhiDevice = nullptr;
    gpu_runtime::GpuRuntime* gpuRuntime = nullptr;
    io::VFS* vfs = nullptr;
    resource::AssetRegistry* assetRegistry = nullptr;
    resource::ResourceRegistry* resourceRegistry = nullptr;
    ecs::World* world = nullptr;
    scene::SceneWorld* sceneWorld = nullptr;
    scene::ComputeWorldTransforms* computeWorldTransforms = nullptr;
    camera::CameraSystem* cameraSystem = nullptr;
    jobs::JobSystem* jobSystem = nullptr;
};

enum class RuntimeViewportOutput : std::uint8_t {
    Swapchain = 0,
    ViewportTexture,
};

enum class RuntimeCameraSource : std::uint8_t {
    EcsWorldCamera = 0,
    ExternalSceneCameraView,
};

enum class RuntimeEnvironmentPolicy : std::uint8_t {
    RequireActiveEnvironment = 0,
    AllowNoEnvironment,
};

struct RenderRuntimeCreateOptions {
    RuntimeViewportOutput output = RuntimeViewportOutput::Swapchain;
    bool bootstrapSampleScene = false;
    RuntimeCameraSource cameraSource = RuntimeCameraSource::EcsWorldCamera;
    RuntimeEnvironmentPolicy environmentPolicy = RuntimeEnvironmentPolicy::RequireActiveEnvironment;
};

struct RenderRuntimeCreateDesc {
    RenderRuntimeContext context;
    const shader::ShaderLibrary& shaderLibrary;
    RenderRuntimeCreateOptions options;
};

struct RenderRuntimeFrameGraphContext {
    frame_graph::FrameGraph& frameGraph;
    std::optional<rhi::FrameResourceContext> frameResource;
};

class RenderRuntimeInstance final {
  public:
    static auto Create(RenderRuntimeCreateDesc desc)
        -> Result<std::unique_ptr<RenderRuntimeInstance>>;

    ~RenderRuntimeInstance();

    RenderRuntimeInstance(const RenderRuntimeInstance&) = delete;
    auto operator=(const RenderRuntimeInstance&) -> RenderRuntimeInstance& = delete;

    [[nodiscard]] auto PipelineId() const noexcept -> render::RenderPipelineId;
    [[nodiscard]] auto BeginFrame(const render::RenderFrameSnapshot& snapshot,
                                  const render::FrameToken& frameToken) -> Result<void>;
    [[nodiscard]] auto Extract(const render::RenderFrameSnapshot& snapshot,
                               render::FrameContext& frameContext) -> Result<void>;
    [[nodiscard]] auto BuildFrameGraph(const render::RenderFrameSnapshot& snapshot,
                                       render::FrameContext& frameContext,
                                       RenderRuntimeFrameGraphContext context) -> Result<void>;
    [[nodiscard]] auto EndFrame(render::RenderFrameSerial serial, bool submitted) -> Result<void>;

    void OnFramebufferResized(std::uint32_t width, std::uint32_t height);
    void Shutdown();

    [[nodiscard]] auto GetViewportColor() const noexcept -> rhi::TextureHandle;
    [[nodiscard]] auto GetViewportColorWidth() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetViewportColorHeight() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetViewportColorFormat() const noexcept -> rhi::Format;
    [[nodiscard]] auto GetViewportColorFrameGraphResource() const noexcept
        -> frame_graph::ResourceHandle;
    [[nodiscard]] auto GetFrameDiagnostics() const noexcept
        -> render_pipeline_forward::ForwardPipelineFrameDiagnostics;

    [[nodiscard]] auto SetViewportRenderSize(std::uint32_t width, std::uint32_t height)
        -> Result<void>;
    [[nodiscard]] auto SetExternalCameraView(const scene::SceneCameraView& view) -> Result<void>;
    void ClearViewportRenderSize() noexcept;

  private:
    RenderRuntimeInstance(std::unique_ptr<render::RenderPipelineInstance> instance,
                          render_pipeline_forward::ForwardRuntimeControls& controls) noexcept;

    std::unique_ptr<render::RenderPipelineInstance> instance_;
    render_pipeline_forward::ForwardRuntimeControls* forwardControls_ = nullptr;
};

} // namespace duct::render_runtime
