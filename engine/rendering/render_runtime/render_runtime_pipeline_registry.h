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
class Runtime;
} // namespace duct::gpu_runtime

namespace duct::io {
class VFS;
} // namespace duct::io

namespace duct::jobs {
class JobSystem;
} // namespace duct::jobs

namespace duct::resource {
class AssetRegistry;
class Registry;
} // namespace duct::resource

namespace duct::scene {
class ComputeWorldTransforms;
class World;
} // namespace duct::scene

namespace duct::scene_renderer {
class RenderSceneSource;
} // namespace duct::scene_renderer

namespace duct::shader {
class Library;
} // namespace duct::shader

namespace duct::frame_graph {
class Graph;
struct Physicalization;
} // namespace duct::frame_graph

namespace duct::render {
class FrameLifecycle;
} // namespace duct::render

namespace duct::render_runtime {

struct Context {
    rhi::Device* rhiDevice = nullptr;
    rhi::PresentationTargetHandle primaryPresentationTarget{};
    gpu_runtime::Runtime* gpuRuntime = nullptr;
    io::VFS* vfs = nullptr;
    resource::AssetRegistry* assetRegistry = nullptr;
    resource::Registry* resourceRegistry = nullptr;
    ecs::World* world = nullptr;
    scene::World* sceneWorld = nullptr;
    scene::ComputeWorldTransforms* computeWorldTransforms = nullptr;
    ecs::System* cameraSystem = nullptr;
    jobs::JobSystem* jobSystem = nullptr;
};

enum class ViewportOutput : std::uint8_t {
    Swapchain = 0,
    ViewportTexture,
};

enum class CameraSource : std::uint8_t {
    EcsWorldCamera = 0,
    ExternalSceneCameraView,
};

enum class EnvironmentPolicy : std::uint8_t {
    RequireActiveEnvironment = 0,
    AllowNoEnvironment,
};

struct PipelineCreateOptions {
    ViewportOutput output = ViewportOutput::Swapchain;
    bool preserveSceneDepth = false;
    EnvironmentPolicy environmentPolicy = EnvironmentPolicy::RequireActiveEnvironment;
};

struct CreateOptions {
    ViewportOutput output = ViewportOutput::Swapchain;
    bool preserveSceneDepth = false;
    CameraSource cameraSource = CameraSource::EcsWorldCamera;
    EnvironmentPolicy environmentPolicy = EnvironmentPolicy::RequireActiveEnvironment;
};

// Observational subset of the active pipeline's residency counters: the frame
// clock plus resident, upload and cumulative eviction counters. The full field
// set is defined by render_residency::Metrics. The provider maps them across
// the pipeline interface; render_runtime keeps no residency dependency and no
// record or handle is exposed.
struct ResidencyDiagnostics {
    std::uint32_t residentMeshCount = 0;
    std::uint32_t residentTextureCount = 0;
    std::uint32_t residentMaterialCount = 0;
    std::uint32_t residentEnvironmentCount = 0;
    std::uint64_t residentMeshBytes = 0;
    std::uint64_t residentTextureBytes = 0;
    std::uint64_t residentMaterialBytes = 0;
    std::uint64_t residentEnvironmentBytes = 0;
    std::uint64_t residentBytes = 0;
    std::uint64_t uploadBytes = 0;
    std::uint32_t failedRequests = 0;
    std::uint32_t evictionRequests = 0;
    std::uint32_t deviceLostInvalidationCount = 0;
    std::uint64_t appliedFrameIndex = 0;
    std::uint64_t evictionsPerformed = 0;
    std::uint64_t evictedBytes = 0;
};

struct FrameDiagnostics {
    std::size_t allowedNoEnvironmentUseCount = 0;
    std::size_t preparedGeometryCount = 0;
    render::ObjectMaskFrameDiagnostics objectMask{};
    ResidencyDiagnostics residency{};
};

class PipelineControls {
  public:
    virtual ~PipelineControls() = default;

    virtual void
    SetFrameResourceContext(std::optional<rhi::FrameResourceContext> context) noexcept = 0;
    virtual void OnFramebufferResized(std::uint32_t width, std::uint32_t height) = 0;
    virtual void Shutdown() = 0;
    virtual void InvalidateFrameInputs() noexcept = 0;

    [[nodiscard]] virtual auto GetPersistentOutput() const noexcept
        -> std::optional<render::OutputTexture> = 0;
    [[nodiscard]] virtual auto GetPublishedSceneColor() const noexcept
        -> std::optional<render::ColorGraphBinding> = 0;
    [[nodiscard]] virtual auto GetPublishedSceneDepth() const noexcept
        -> std::optional<render::DepthGraphBinding> = 0;
    [[nodiscard]] virtual auto GetPublishedDisplayColor() const noexcept
        -> std::optional<render::ColorGraphBinding> = 0;
    [[nodiscard]] virtual auto GetFrameDiagnostics() const noexcept -> FrameDiagnostics = 0;

    [[nodiscard]] virtual auto SetFrameSettings(PipelineFrameSettings settings) -> Result<void> = 0;
    [[nodiscard]] virtual auto ConfigureOverlayPasses(render::OverlaySetDesc overlaySet)
        -> Result<void> = 0;
    [[nodiscard]] virtual auto ClearOverlayPasses() -> Result<void> = 0;

    [[nodiscard]] virtual auto BindFrameLifecycle(render::FrameLifecycle& lifecycle)
        -> Result<void> = 0;
    [[nodiscard]] virtual auto PhysicalizeFrameGraph(frame_graph::Graph& graph,
                                                     rhi::FrameResourceContext frameResource,
                                                     rhi::GpuRetirementToken rollbackToken)
        -> Result<frame_graph::Physicalization> = 0;
    [[nodiscard]] virtual auto SubmitPhysicalizedFrame(rhi::FrameResourceContext frameResource,
                                                       rhi::GpuRetirementToken token)
        -> Result<void> = 0;
    [[nodiscard]] virtual auto AbortPhysicalizedFrame(rhi::FrameResourceContext frameResource,
                                                      rhi::GpuRetirementToken token)
        -> Result<void> = 0;
};

struct PipelineCreateRequest {
    PipelineDeviceServices device;
    const shader::Library& shaderLibrary;
    PipelineCreateOptions options;
    render::PipelineId pipelineId;
    render::CapabilityReport capabilities;
    const scene_renderer::RenderSceneSource& sceneSource;
};

struct PipelineCreation {
    std::unique_ptr<render::PipelineInstance> instance;
    std::unique_ptr<PipelineControls> controls;
};

class PipelineProvider {
  public:
    virtual ~PipelineProvider() = default;

    [[nodiscard]] virtual auto PipelineId() const noexcept -> render::PipelineId = 0;
    [[nodiscard]] virtual auto Descriptor() const noexcept -> const render::RegistryDescriptor& = 0;
    [[nodiscard]] virtual auto Create(const PipelineCreateRequest& request) const
        -> Result<PipelineCreation> = 0;
};

class PipelineRegistry {
  public:
    [[nodiscard]] auto Register(std::unique_ptr<PipelineProvider> provider) -> Result<void>;

    [[nodiscard]] auto Find(const render::PipelineId& pipelineId) const
        -> Result<std::reference_wrapper<const PipelineProvider>>;

    [[nodiscard]] auto Create(const PipelineCreateRequest& request) const
        -> Result<PipelineCreation>;

    [[nodiscard]] auto Size() const noexcept -> std::size_t { return providers_.size(); }

  private:
    render::Registry descriptors_;
    std::unordered_map<std::string, std::unique_ptr<PipelineProvider>> providers_;
};

} // namespace duct::render_runtime
