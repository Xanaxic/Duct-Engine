#pragma once

#include "engine/resource/resource_handle.h"

#include "engine/core/error/result.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/pipelines/forward/forward_pipeline_diagnostics.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/render_core/render_output_content.h"
#include "engine/rendering/render_core/render_output_texture.h"
#include "engine/rendering/render_core/render_overlay.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cstdint>
#include <optional>

namespace duct::frame_graph {
class Graph;
struct Physicalization;
} // namespace duct::frame_graph

namespace duct::render {
class FrameLifecycle;
} // namespace duct::render

namespace duct::resource {
class LightmapResource;
} // namespace duct::resource

namespace duct::render_pipeline_forward {

// Typed Forward controls. Product code consumes PipelineControls; this type is
// Forward-internal and is adapted by ForwardRuntimeControlAdapter in the provider.
class RuntimeControls {
  public:
    virtual ~RuntimeControls() = default;

    virtual void
    SetFrameResourceContext(std::optional<rhi::FrameResourceContext> context) noexcept = 0;
    virtual void OnFramebufferResized(std::uint32_t width, std::uint32_t height) = 0;
    virtual void Shutdown() = 0;
    virtual void InvalidateFrameInputs() noexcept = 0;

    [[nodiscard]] virtual auto GetPersistentOutput(const render::OutputId& outputId) const noexcept
        -> std::optional<render::OutputTexture> = 0;
    [[nodiscard]] virtual auto
    GetPublishedSceneColor(const render::OutputId& outputId) const noexcept
        -> std::optional<render::ColorGraphBinding> = 0;
    [[nodiscard]] virtual auto
    GetPublishedSceneDepth(const render::OutputId& outputId) const noexcept
        -> std::optional<render::DepthGraphBinding> = 0;
    [[nodiscard]] virtual auto
    GetPublishedSceneViewNormal(const render::OutputId& outputId) const noexcept
        -> std::optional<render::GraphTextureBinding> = 0;
    [[nodiscard]] virtual auto
    GetPublishedDisplayColor(const render::OutputId& outputId) const noexcept
        -> std::optional<render::ColorGraphBinding> = 0;
    [[nodiscard]] virtual auto AcquireRayBuildMesh(resource::Handle<resource::MeshResource> handle)
        -> Result<render::RayBuildMeshLease> = 0;
    [[nodiscard]] virtual auto PrepareLightmap(resource::Handle<resource::LightmapResource> handle)
        -> Result<bool> = 0;
    [[nodiscard]] virtual auto GetFrameDiagnostics() const noexcept -> PipelineFrameDiagnostics = 0;
    [[nodiscard]] virtual auto GetMaterialStreamingMetrics() const noexcept
        -> render::MaterialStreamingMetrics = 0;
    [[nodiscard]] virtual auto GetOutputContent(const render::OutputId& outputId) const
        -> std::optional<render::OutputContent> = 0;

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

} // namespace duct::render_pipeline_forward
