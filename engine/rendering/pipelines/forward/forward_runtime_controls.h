#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/pipelines/forward/forward_pipeline_diagnostics.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/render_core/render_output_texture.h"
#include "engine/rendering/render_core/render_overlay.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cstdint>
#include <optional>

namespace duct::frame_graph {
class FrameGraph;
struct FrameGraphPhysicalization;
} // namespace duct::frame_graph

namespace duct::render {
class RenderFrameLifecycle;
} // namespace duct::render

namespace duct::render_pipeline_forward {

// Typed Forward controls. Product code consumes RenderRuntimePipelineControls; this type is
// Forward-internal and is adapted by ForwardRuntimeControlAdapter in the provider.
class ForwardRuntimeControls {
  public:
    virtual ~ForwardRuntimeControls() = default;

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
        -> ForwardPipelineFrameDiagnostics = 0;

    [[nodiscard]] virtual auto SetFrameSettings(ForwardPipelineFrameSettings settings)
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

} // namespace duct::render_pipeline_forward
