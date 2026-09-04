#pragma once

#include "engine/rendering/pipelines/forward/forward_pipeline_frame_state.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward/traditional_geometry_backend.h"
#include "engine/rendering/render_transient_runtime/gpu_runtime_ledger_sink.h"
#include "engine/rendering/render_transient_runtime/transient_resource_pool.h"
#include "engine/rendering/shader_system/shader_library.h"

#include <memory>
#include <optional>

namespace duct::render_pipeline_forward {

struct ForwardRenderPipelineCreateDesc {
    ForwardSceneRuntimeContext runtime;
    const shader::ShaderLibrary& shaderLibrary;
    ForwardPipelineCreateOptions options;
};

class ForwardRenderPipelineAssemblyServices final : public render::RenderPipelineAssemblyServices {
  public:
    explicit ForwardRenderPipelineAssemblyServices(ForwardRenderPipelineCreateDesc desc) noexcept;

    [[nodiscard]] auto PipelineId() const noexcept -> render::RenderPipelineId override;
    [[nodiscard]] auto Desc() const noexcept -> const ForwardRenderPipelineCreateDesc&;

  private:
    ForwardRenderPipelineCreateDesc desc_;
};

class ForwardRenderPipelineInstance final : public render::RenderPipelineInstance,
                                            public ForwardRuntimeControls {
  public:
    static auto Create(ForwardRenderPipelineCreateDesc desc)
        -> Result<std::unique_ptr<ForwardRenderPipelineInstance>>;

    ~ForwardRenderPipelineInstance() override;

    ForwardRenderPipelineInstance(const ForwardRenderPipelineInstance&) = delete;
    auto operator=(const ForwardRenderPipelineInstance&) -> ForwardRenderPipelineInstance& = delete;

    [[nodiscard]] auto BeginFrame(const render::RenderFrameBeginContext& context)
        -> Result<void> override;
    [[nodiscard]] auto Extract(const render::RenderExtractContext& context)
        -> Result<void> override;
    [[nodiscard]] auto BuildGraph(const render::RenderGraphBuildContext& context)
        -> Result<void> override;
    [[nodiscard]] auto EndFrame(const render::RenderFrameEndContext& context)
        -> Result<void> override;

    void
    SetFrameResourceContext(std::optional<rhi::FrameResourceContext> context) noexcept override;
    void OnFramebufferResized(std::uint32_t width, std::uint32_t height) override;
    void Shutdown() override;

    [[nodiscard]] auto GetViewportColor() const noexcept -> rhi::TextureHandle override;
    [[nodiscard]] auto GetViewportColorWidth() const noexcept -> std::uint32_t override;
    [[nodiscard]] auto GetViewportColorHeight() const noexcept -> std::uint32_t override;
    [[nodiscard]] auto GetViewportColorFormat() const noexcept -> rhi::Format override;
    [[nodiscard]] auto GetViewportColorFrameGraphResource() const noexcept
        -> frame_graph::ResourceHandle override;
    [[nodiscard]] auto GetSceneColorFrameGraphResource() const noexcept
        -> frame_graph::ResourceHandle override;
    [[nodiscard]] auto GetSceneDepthFrameGraphResource() const noexcept
        -> frame_graph::ResourceHandle override;
    [[nodiscard]] auto GetOverlayMeshDraws() const noexcept
        -> std::span<const render::RenderOverlayMeshDraw> override;
    [[nodiscard]] auto GetFrameDiagnostics() const noexcept
        -> ForwardPipelineFrameDiagnostics override;

    [[nodiscard]] auto SetViewportRenderSize(std::uint32_t width, std::uint32_t height)
        -> Result<void> override;
    [[nodiscard]] auto SetExternalCameraView(const scene::SceneCameraView& view)
        -> Result<void> override;
    [[nodiscard]] auto
    SetEnvironmentOverride(std::optional<ForwardEnvironmentOverride> environmentOverride)
        -> Result<void> override;
    [[nodiscard]] auto SetClearColor(rhi::ClearColor clearColor) -> Result<void> override;
    [[nodiscard]] auto ConfigureOverlayPasses(render::RenderOverlaySetDesc overlaySet)
        -> Result<void> override;
    void ClearViewportRenderSize() noexcept override;
    void ClearOverlayPasses() noexcept override;
    [[nodiscard]] auto BindFrameLifecycle(render::RenderFrameLifecycle& lifecycle)
        -> Result<void> override;
    [[nodiscard]] auto PhysicalizeFrameGraph(frame_graph::FrameGraph& graph,
                                             rhi::FrameResourceContext frameResource,
                                             rhi::GpuRetirementToken rollbackToken)
        -> Result<frame_graph::FrameGraphPhysicalization> override;
    [[nodiscard]] auto SubmitPhysicalizedFrame(rhi::FrameResourceContext frameResource,
                                               rhi::GpuRetirementToken token)
        -> Result<void> override;
    [[nodiscard]] auto AbortPhysicalizedFrame(rhi::FrameResourceContext frameResource,
                                              rhi::GpuRetirementToken token)
        -> Result<void> override;

  private:
    ForwardRenderPipelineInstance(ForwardSceneRuntimeContext runtime,
                                  std::unique_ptr<TraditionalGeometryBackend> backend) noexcept;

    [[nodiscard]] auto EnsureTransientRuntime(rhi::FrameResourceContext frameResource)
        -> Result<void>;
    [[nodiscard]] auto ReleaseQueuedTransientResources() -> Result<void>;

    ForwardSceneRuntimeContext runtime_;
    std::unique_ptr<TraditionalGeometryBackend> backend_;
    std::optional<rhi::FrameResourceContext> frameResource_;
    ForwardPipelineFrameStateMachine frameState_;
    std::optional<render_transient_runtime::TransientResourcePool> transientPool_;
    std::optional<render_transient_runtime::GpuRuntimeLedgerSink> ledgerSink_;
    std::optional<rhi::GpuRetirementToken> queuedReleaseToken_;
    render::RenderFrameLifecycle* frameLifecycle_ = nullptr;
};

} // namespace duct::render_pipeline_forward
