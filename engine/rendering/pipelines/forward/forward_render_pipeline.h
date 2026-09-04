#pragma once

#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/pipelines/forward/forward_environment_override.h"
#include "engine/rendering/pipelines/forward/forward_pipeline_diagnostics.h"
#include "engine/rendering/render_core/render_overlay.h"
#include "engine/rendering/render_core/render_pipeline.h"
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

namespace duct::render_pipeline_forward {

inline const render::RenderPipelineId kForwardRenderPipelineId{"duct.forward"};

class ForwardRuntimeControls {
  public:
    virtual ~ForwardRuntimeControls() = default;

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
    /// invalidated when the next Extract begins or the pipeline shuts down.
    [[nodiscard]] virtual auto GetOverlayMeshDraws() const noexcept
        -> std::span<const render::RenderOverlayMeshDraw> = 0;
    [[nodiscard]] virtual auto GetFrameDiagnostics() const noexcept
        -> ForwardPipelineFrameDiagnostics = 0;

    [[nodiscard]] virtual auto SetViewportRenderSize(std::uint32_t width, std::uint32_t height)
        -> Result<void> = 0;
    [[nodiscard]] virtual auto SetExternalCameraView(const scene::SceneCameraView& view)
        -> Result<void> = 0;
    [[nodiscard]] virtual auto
    SetEnvironmentOverride(std::optional<ForwardEnvironmentOverride> environmentOverride)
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

class ForwardRenderPipeline final : public render::IRenderPipeline {
  public:
    [[nodiscard]] auto PipelineId() const noexcept -> render::RenderPipelineId override;
    [[nodiscard]] auto CreateInstance(const render::RenderPipelineCreateContext& context)
        -> Result<std::unique_ptr<render::RenderPipelineInstance>> override;
};

} // namespace duct::render_pipeline_forward
