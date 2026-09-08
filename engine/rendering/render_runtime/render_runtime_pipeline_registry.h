#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/asset_id.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/render_core/frame_context.h"
#include "engine/rendering/render_core/object_mask.h"
#include "engine/rendering/render_core/render_output_texture.h"
#include "engine/rendering/render_core/render_overlay.h"
#include "engine/rendering/render_core/render_pipeline.h"
#include "engine/rendering/render_core/render_registry.h"
#include "engine/rendering/render_runtime/render_pipeline_device_services.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace duct::ecs {
class System;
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

namespace duct::resource {
class AssetRegistry;
class ResourceRegistry;
} // namespace duct::resource

namespace duct::scene {
class ComputeWorldTransforms;
class SceneWorld;
} // namespace duct::scene

namespace duct::scene_renderer {
class RenderSceneSource;
} // namespace duct::scene_renderer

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
    rhi::RHIDevice* rhiDevice = nullptr;
    rhi::PresentationTargetHandle primaryPresentationTarget{};
    gpu_runtime::GpuRuntime* gpuRuntime = nullptr;
    io::VFS* vfs = nullptr;
    resource::AssetRegistry* assetRegistry = nullptr;
    resource::ResourceRegistry* resourceRegistry = nullptr;
    ecs::World* world = nullptr;
    scene::SceneWorld* sceneWorld = nullptr;
    scene::ComputeWorldTransforms* computeWorldTransforms = nullptr;
    ecs::System* cameraSystem = nullptr;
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

struct RenderRuntimePipelineCreateOptions {
    RuntimeViewportOutput output = RuntimeViewportOutput::Swapchain;
    bool preserveSceneDepth = false;
    RuntimeEnvironmentPolicy environmentPolicy = RuntimeEnvironmentPolicy::RequireActiveEnvironment;
};

struct RenderRuntimeCreateOptions {
    RuntimeViewportOutput output = RuntimeViewportOutput::Swapchain;
    bool preserveSceneDepth = false;
    RuntimeCameraSource cameraSource = RuntimeCameraSource::EcsWorldCamera;
    RuntimeEnvironmentPolicy environmentPolicy = RuntimeEnvironmentPolicy::RequireActiveEnvironment;
};

struct RenderRuntimeFrameDiagnostics {
    std::size_t allowedNoEnvironmentUseCount = 0;
    std::size_t preparedGeometryCount = 0;
    render::ObjectMaskFrameDiagnostics objectMask{};
};

class RenderRuntimePipelineControls {
  public:
    virtual ~RenderRuntimePipelineControls() = default;

    virtual void
    SetFrameResourceContext(std::optional<rhi::FrameResourceContext> context) noexcept = 0;
    virtual void OnFramebufferResized(std::uint32_t width, std::uint32_t height) = 0;
    virtual void Shutdown() = 0;
    virtual void InvalidateFrameInputs() noexcept = 0;

    [[nodiscard]] virtual auto GetPersistentOutput() const noexcept
        -> std::optional<render::RenderOutputTexture> = 0;
    [[nodiscard]] virtual auto GetPublishedSceneColor() const noexcept
        -> std::optional<render::RenderColorGraphBinding> = 0;
    [[nodiscard]] virtual auto GetPublishedSceneDepth() const noexcept
        -> std::optional<render::RenderDepthGraphBinding> = 0;
    [[nodiscard]] virtual auto GetPublishedDisplayColor() const noexcept
        -> std::optional<render::RenderColorGraphBinding> = 0;
    [[nodiscard]] virtual auto GetFrameDiagnostics() const noexcept
        -> RenderRuntimeFrameDiagnostics = 0;

    [[nodiscard]] virtual auto SetFrameSettings(RenderPipelineFrameSettings settings)
        -> Result<void> = 0;
    [[nodiscard]] virtual auto ConfigureOverlayPasses(render::RenderOverlaySetDesc overlaySet)
        -> Result<void> = 0;
    [[nodiscard]] virtual auto ClearOverlayPasses() -> Result<void> = 0;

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
    RenderPipelineDeviceServices device;
    const shader::ShaderLibrary& shaderLibrary;
    RenderRuntimePipelineCreateOptions options;
    render::RenderPipelineId pipelineId;
    render::RenderCapabilityReport capabilities;
    const scene_renderer::RenderSceneSource& sceneSource;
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
