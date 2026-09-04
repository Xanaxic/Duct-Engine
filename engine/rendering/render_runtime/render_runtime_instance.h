#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/render_core/frame_context.h"
#include "engine/rendering/render_core/render_overlay.h"
#include "engine/rendering/render_runtime/render_runtime_pipeline_registry.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/scene/components/camera_view.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace duct::frame_graph {
class FrameGraph;
struct FrameGraphPhysicalization;
} // namespace duct::frame_graph

namespace duct::render {
class RenderFrameLifecycle;
} // namespace duct::render

namespace duct::render_runtime {

struct RenderRuntimeCreateDesc {
    RenderRuntimeContext context{};
    const shader::ShaderLibrary& shaderLibrary;
    RenderRuntimeCreateOptions options{};
    render::RenderPipelineId pipelineId{};
    const RenderRuntimePipelineRegistry* pipelineRegistry = nullptr;
};

struct RenderRuntimeFrameGraphContext {
    frame_graph::FrameGraph& frameGraph;
    std::optional<rhi::FrameResourceContext> frameResource;
    std::span<const rhi::AcquiredPresentationTarget> acquiredPresentationTargets{};
    std::span<const rhi::UnavailablePresentationTarget> unavailablePresentationTargets{};
    std::span<const rhi::FailedPresentationTargetAcquire> failedPresentationTargets{};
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
    [[nodiscard]] auto GetSceneColorFrameGraphResource() const noexcept
        -> frame_graph::ResourceHandle;
    [[nodiscard]] auto GetSceneDepthFrameGraphResource() const noexcept
        -> frame_graph::ResourceHandle;
    /// Returns renderer-ready overlay draws only after a successful Extract. A failed Extract
    /// exposes an empty view rather than the previous or partial frame. The borrowed view is
    /// invalidated when the next Extract begins or Shutdown is called.
    [[nodiscard]] auto GetOverlayMeshDraws() const noexcept
        -> std::span<const render::RenderOverlayMeshDraw>;
    [[nodiscard]] auto GetFrameDiagnostics() const noexcept -> RenderRuntimeFrameDiagnostics;

    [[nodiscard]] auto SetViewportRenderSize(std::uint32_t width, std::uint32_t height)
        -> Result<void>;
    [[nodiscard]] auto SetExternalCameraView(const scene::SceneCameraView& view) -> Result<void>;
    [[nodiscard]] auto
    SetEnvironmentOverride(std::optional<RenderRuntimeEnvironmentOverride> environmentOverride)
        -> Result<void>;
    [[nodiscard]] auto SetClearColor(rhi::ClearColor clearColor) -> Result<void>;
    [[nodiscard]] auto ConfigureOverlayPasses(render::RenderOverlaySetDesc overlaySet)
        -> Result<void>;
    void ClearViewportRenderSize() noexcept;
    void ClearOverlayPasses() noexcept;

    [[nodiscard]] auto BindFrameLifecycle(render::RenderFrameLifecycle& lifecycle) -> Result<void>;
    [[nodiscard]] auto PhysicalizeFrameGraph(frame_graph::FrameGraph& graph,
                                             rhi::FrameResourceContext frameResource,
                                             rhi::GpuRetirementToken rollbackToken)
        -> Result<frame_graph::FrameGraphPhysicalization>;
    [[nodiscard]] auto SubmitPhysicalizedFrame(rhi::FrameResourceContext frameResource,
                                               rhi::GpuRetirementToken token) -> Result<void>;
    [[nodiscard]] auto AbortPhysicalizedFrame(rhi::FrameResourceContext frameResource,
                                              rhi::GpuRetirementToken token) -> Result<void>;

  private:
    RenderRuntimeInstance(std::unique_ptr<render::RenderPipelineInstance> instance,
                          std::unique_ptr<RenderRuntimePipelineControls> controls,
                          render::RenderPipelineId pipelineId) noexcept;

    std::unique_ptr<render::RenderPipelineInstance> instance_;
    std::unique_ptr<RenderRuntimePipelineControls> controls_;
    render::RenderPipelineId pipelineId_;
};

} // namespace duct::render_runtime
