#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/asset_id.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/render_core/frame_context.h"
#include "engine/rendering/render_core/render_overlay.h"
#include "engine/rendering/render_core/render_pipeline.h"
#include "engine/rendering/render_core/render_registry.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/scene/components/camera_view.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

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

namespace duct::frame_graph {
class FrameGraph;
struct FrameGraphPhysicalization;
} // namespace duct::frame_graph

namespace duct::render {
class RenderFrameLifecycle;
} // namespace duct::render

namespace duct::render_runtime {

struct RenderRuntimeContext {
    platform::Window* window = nullptr;
    rhi::RHIDevice* rhiDevice = nullptr;
    rhi::PresentationTargetHandle primaryPresentationTarget{};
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
    bool preserveSceneDepth = false;
    RuntimeCameraSource cameraSource = RuntimeCameraSource::EcsWorldCamera;
    RuntimeEnvironmentPolicy environmentPolicy = RuntimeEnvironmentPolicy::RequireActiveEnvironment;
};

struct RenderRuntimeFrameDiagnostics {
    std::size_t allowedNoEnvironmentUseCount = 0;
};

struct RenderRuntimeEnvironmentOverride {
    core::AssetId environmentAssetId{};
    bool drawSkybox = false;
};

class RenderRuntimePipelineControls {
  public:
    virtual ~RenderRuntimePipelineControls() = default;

    virtual void
    SetFrameResourceContext(std::optional<rhi::FrameResourceContext> context) noexcept = 0;
    virtual void OnFramebufferResized(std::uint32_t width, std::uint32_t height) = 0;
    virtual void Shutdown() = 0;

    [[nodiscard]] virtual auto GetViewportColor() const noexcept -> rhi::TextureHandle = 0;
    [[nodiscard]] virtual auto GetViewportColorWidth() const noexcept -> std::uint32_t = 0;
    [[nodiscard]] virtual auto GetViewportColorHeight() const noexcept -> std::uint32_t = 0;
    [[nodiscard]] virtual auto GetViewportColorFormat() const noexcept -> rhi::Format = 0;
    [[nodiscard]] virtual auto GetViewportColorFrameGraphResource() const noexcept
        -> frame_graph::ResourceHandle = 0;
    [[nodiscard]] virtual auto GetSceneColorFrameGraphResource() const noexcept
        -> frame_graph::ResourceHandle = 0;
    [[nodiscard]] virtual auto GetSceneDepthFrameGraphResource() const noexcept
        -> frame_graph::ResourceHandle = 0;
    /// Returns renderer-ready overlay draws only after a successful Extract. A failed Extract
    /// exposes an empty view rather than the previous or partial frame. The borrowed view is
    /// invalidated when the next Extract begins or the runtime shuts down.
    [[nodiscard]] virtual auto GetOverlayMeshDraws() const noexcept
        -> std::span<const render::RenderOverlayMeshDraw> = 0;
    [[nodiscard]] virtual auto GetFrameDiagnostics() const noexcept
        -> RenderRuntimeFrameDiagnostics = 0;

    [[nodiscard]] virtual auto SetViewportRenderSize(std::uint32_t width, std::uint32_t height)
        -> Result<void> = 0;
    [[nodiscard]] virtual auto SetExternalCameraView(const scene::SceneCameraView& view)
        -> Result<void> = 0;
    [[nodiscard]] virtual auto
    SetEnvironmentOverride(std::optional<RenderRuntimeEnvironmentOverride> environmentOverride)
        -> Result<void> = 0;
    [[nodiscard]] virtual auto SetClearColor(rhi::ClearColor clearColor) -> Result<void> = 0;
    [[nodiscard]] virtual auto ConfigureOverlayPasses(render::RenderOverlaySetDesc overlaySet)
        -> Result<void> = 0;
    virtual void ClearViewportRenderSize() noexcept = 0;
    virtual void ClearOverlayPasses() noexcept = 0;

    [[nodiscard]] virtual auto BindFrameLifecycle(render::RenderFrameLifecycle& lifecycle)
        -> Result<void> = 0;
    [[nodiscard]] virtual auto PhysicalizeFrameGraph(frame_graph::FrameGraph& graph,
                                                     rhi::FrameResourceContext frameResource,
                                                     rhi::GpuRetirementToken rollbackToken)
        -> Result<frame_graph::FrameGraphPhysicalization> = 0;
    [[nodiscard]] virtual auto SubmitPhysicalizedFrame(rhi::FrameResourceContext frameResource,
                                                       rhi::GpuRetirementToken token)
        -> Result<void> = 0;
    [[nodiscard]] virtual auto AbortPhysicalizedFrame(rhi::FrameResourceContext frameResource,
                                                      rhi::GpuRetirementToken token)
        -> Result<void> = 0;
};

struct RenderRuntimePipelineCreateRequest {
    RenderRuntimeContext context;
    const shader::ShaderLibrary& shaderLibrary;
    RenderRuntimeCreateOptions options;
    render::RenderPipelineId pipelineId;
    render::RenderCapabilityReport capabilities;
};

struct RenderRuntimePipelineCreation {
    std::unique_ptr<render::RenderPipelineInstance> instance;
    std::unique_ptr<RenderRuntimePipelineControls> controls;
};

class RenderRuntimePipelineProvider {
  public:
    virtual ~RenderRuntimePipelineProvider() = default;

    [[nodiscard]] virtual auto PipelineId() const noexcept -> render::RenderPipelineId = 0;
    [[nodiscard]] virtual auto Descriptor() const noexcept
        -> const render::RenderRegistryDescriptor& = 0;
    [[nodiscard]] virtual auto Create(const RenderRuntimePipelineCreateRequest& request) const
        -> Result<RenderRuntimePipelineCreation> = 0;
};

class RenderRuntimePipelineRegistry {
  public:
    [[nodiscard]] auto Register(std::unique_ptr<RenderRuntimePipelineProvider> provider)
        -> Result<void>;

    [[nodiscard]] auto Find(const render::RenderPipelineId& pipelineId) const
        -> Result<std::reference_wrapper<const RenderRuntimePipelineProvider>>;

    [[nodiscard]] auto Create(const RenderRuntimePipelineCreateRequest& request) const
        -> Result<RenderRuntimePipelineCreation>;

    [[nodiscard]] auto Size() const noexcept -> std::size_t { return providers_.size(); }

  private:
    render::RenderRegistry descriptors_;
    std::unordered_map<std::string, std::unique_ptr<RenderRuntimePipelineProvider>> providers_;
};

} // namespace duct::render_runtime
