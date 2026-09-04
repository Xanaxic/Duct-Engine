#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/pipelines/forward/forward_environment_override.h"
#include "engine/rendering/pipelines/forward/forward_pipeline_diagnostics.h"
#include "engine/rendering/render_core/render_overlay.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/rendering/scene_renderer/render_item.h"
#include "engine/scene/components/camera_view.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace duct::camera {
class CameraSystem;
} // namespace duct::camera

namespace duct::ecs {
class World;
} // namespace duct::ecs

namespace duct::frame_graph {
class FrameGraph;
struct FrameGraphPhysicalization;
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

namespace duct::shader {
class ShaderLibrary;
} // namespace duct::shader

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

namespace duct::render_pipeline_forward {

struct ForwardSceneRuntimeContext {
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

struct ForwardFrameGraphContext {
    ForwardSceneRuntimeContext runtime;
    frame_graph::FrameGraph& frameGraph;
    std::optional<rhi::FrameResourceContext> frameResource;
    std::span<const rhi::AcquiredPresentationTarget> acquiredPresentationTargets{};
    std::span<const rhi::UnavailablePresentationTarget> unavailablePresentationTargets{};
    std::span<const rhi::FailedPresentationTargetAcquire> failedPresentationTargets{};
};

/// Where TraditionalGeometryBackend's tonemap pass writes its LDR output.
enum class ForwardViewportOutput : std::uint8_t {
    Swapchain =
        0, ///< Tonemap straight to the swapchain (Present). Default; used by runtime "scene" mode.
    ViewportTexture, ///< Tonemap into an owned LDR ViewportColor texture (ShaderRead) for editor
                     ///< compositing.
};

enum class ForwardCameraSource : std::uint8_t {
    EcsWorldCamera = 0,
    ExternalSceneCameraView,
};

enum class ForwardEnvironmentPolicy : std::uint8_t {
    RequireActiveEnvironment = 0,
    AllowNoEnvironment,
};

struct ForwardPipelineCreateOptions {
    ForwardViewportOutput output = ForwardViewportOutput::Swapchain;
    bool bootstrapSampleScene = false;
    bool preserveSceneDepth = false;
    ForwardCameraSource cameraSource = ForwardCameraSource::EcsWorldCamera;
    ForwardEnvironmentPolicy environmentPolicy = ForwardEnvironmentPolicy::RequireActiveEnvironment;
};

struct ForwardDrawQueuePipelineState {
    rhi::DepthStencilState depthStencil{};
    rhi::ColorBlendState colorBlend{};
};

[[nodiscard]] auto MakeForwardDrawQueuePipelineState(scene_renderer::RenderQueue queue,
                                                     rhi::Format depthFormat)
    -> Result<ForwardDrawQueuePipelineState>;

[[nodiscard]] auto
SortForwardTransparentRenderItems(std::span<const scene_renderer::RenderItem> items,
                                  const math::float4x4& viewMatrix)
    -> Result<std::vector<std::size_t>>;

// Internal bridge for the current traditional forward geometry submission path.
// ForwardRenderPipeline consumes RenderItemBatch publicly. Shader bytecode and bind layout are
// sourced from ShaderLibrary/reflection; the remaining bridge scope is fixed vertex/indexed draw
// submission until later RF batches replace that backend-local path.
class TraditionalGeometryBackend final {
  public:
    static auto Create(ForwardSceneRuntimeContext& context,
                       const shader::ShaderLibrary& shaderLibrary,
                       ForwardPipelineCreateOptions options = {})
        -> Result<std::unique_ptr<TraditionalGeometryBackend>>;

    ~TraditionalGeometryBackend();

    TraditionalGeometryBackend(const TraditionalGeometryBackend&) = delete;
    auto operator=(const TraditionalGeometryBackend&) -> TraditionalGeometryBackend& = delete;
    TraditionalGeometryBackend(TraditionalGeometryBackend&&) noexcept = default;
    auto operator=(TraditionalGeometryBackend&&) noexcept -> TraditionalGeometryBackend& = default;

    [[nodiscard]] auto Name() const noexcept -> std::string_view;
    auto Tick(ForwardSceneRuntimeContext& runtime) -> Result<void>;
    auto BuildFrameGraph(ForwardFrameGraphContext& context) -> Result<void>;
    auto PreparePhysicalizedFrame(const frame_graph::FrameGraphPhysicalization& physicalization)
        -> Result<void>;
    void EndFrame(bool submitted) noexcept;
    void OnFramebufferResized(ForwardSceneRuntimeContext& runtime, std::uint32_t width,
                              std::uint32_t height);
    void Shutdown(ForwardSceneRuntimeContext& runtime);

    /// The LDR ViewportColor texture the tonemap pass writes when created in
    /// ViewportTexture mode. Returns an invalid handle in Swapchain mode.
    [[nodiscard]] auto GetViewportColor() const noexcept -> rhi::TextureHandle;
    [[nodiscard]] auto GetViewportColorWidth() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetViewportColorHeight() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetViewportColorFormat() const noexcept -> rhi::Format;
    [[nodiscard]] auto GetViewportColorFrameGraphResource() const noexcept
        -> frame_graph::ResourceHandle;
    [[nodiscard]] auto GetSceneColorFrameGraphResource() const noexcept
        -> frame_graph::ResourceHandle;
    [[nodiscard]] auto GetSceneDepthFrameGraphResource() const noexcept
        -> frame_graph::ResourceHandle;
    /// Returns renderer-ready mesh draws only after Tick completes successfully. The borrowed view
    /// is invalidated when the next Tick begins or this backend shuts down; failed ticks publish an
    /// empty view.
    [[nodiscard]] auto GetOverlayMeshDraws() const noexcept
        -> std::span<const render::RenderOverlayMeshDraw>;
    [[nodiscard]] auto GetFrameDiagnostics() const noexcept
        -> const ForwardPipelineFrameDiagnostics&;

    /// Override the offscreen render resolution (SceneColor / SceneDepth /
    /// ViewportColor) so it follows an editor viewport panel instead of the
    /// swapchain extent. Zero width or height is rejected. The swapchain pass is
    /// unaffected — only the offscreen targets the editor samples into a panel.
    /// Used by the editor render path in ViewportTexture mode; runtime "scene"
    /// mode never sets this, so its behaviour is unchanged.
    auto SetViewportRenderSize(std::uint32_t width, std::uint32_t height) -> Result<void>;

    /// Submit the editor-owned camera snapshot for the next Tick() in
    /// ExternalSceneCameraView mode. It is a per-frame input: Tick() consumes
    /// and clears it so stale editor camera state cannot become a hidden
    /// persistent fallback.
    auto SetExternalCameraView(const scene::SceneCameraView& view) -> Result<void>;

    /// Set a caller-owned environment asset used only when the scene has no
    /// active EnvironmentComponent. The backend resolves the asset into its
    /// residency-owned bind group; callers never own the GPU lifetime.
    auto SetEnvironmentOverride(std::optional<ForwardEnvironmentOverride> environmentOverride)
        -> Result<void>;

    auto SetClearColor(rhi::ClearColor clearColor) -> Result<void>;
    auto ConfigureOverlayPasses(render::RenderOverlaySetDesc overlaySet) -> Result<void>;

    /// Clear a previously set viewport render-size override, reverting the
    /// offscreen targets to follow the swapchain extent.
    void ClearViewportRenderSize() noexcept;
    void ClearOverlayPasses() noexcept;

    TraditionalGeometryBackend() noexcept;

  private:
    struct Impl;
    friend auto RegisterForwardTraditionalGeometryScene(Impl& impl) -> Result<void>;
    void DestroyImpl() noexcept;

    std::unique_ptr<Impl> impl_;
};

} // namespace duct::render_pipeline_forward
