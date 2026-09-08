#pragma once

#include "engine/rendering/pipelines/forward/forward_environment.h"
#include "engine/rendering/pipelines/forward/forward_frame_target_manager.h"
#include "engine/rendering/pipelines/forward/forward_geometry_pass.h"
#include "engine/rendering/pipelines/forward/forward_material_bindings.h"
#include "engine/rendering/pipelines/forward/forward_pipeline_frame_state.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward/forward_runtime_controls.h"
#include "engine/rendering/pipelines/forward/hdri_sky_pass.h"
#include "engine/rendering/pipelines/forward/indexed_object_mask_pass.h"
#include "engine/rendering/postprocess/post_chain.h"
#include "engine/rendering/render_transient_runtime/gpu_runtime_ledger_sink.h"
#include "engine/rendering/render_transient_runtime/transient_resource_pool.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/shader_system/shader_library.h"

#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace duct::frame_graph {
class FrameGraph;
} // namespace duct::frame_graph

namespace duct::render_residency {
class RenderResidencyManager;
} // namespace duct::render_residency

namespace duct::scene_renderer {
class RenderSceneSource;
} // namespace duct::scene_renderer

namespace duct::render_pipeline_forward {

struct ForwardFrameGraphContext {
    rhi::PresentationTargetHandle primaryPresentationTarget{};
    frame_graph::FrameGraph& frameGraph;
    std::optional<rhi::FrameResourceContext> frameResource;
    std::span<const rhi::AcquiredPresentationTarget> acquiredPresentationTargets{};
    std::span<const rhi::UnavailablePresentationTarget> unavailablePresentationTargets{};
    std::span<const rhi::FailedPresentationTargetAcquire> failedPresentationTargets{};
};

struct ForwardRenderPipelineCreateDesc {
    ForwardPipelineDeviceServices device;
    const shader::ShaderLibrary& shaderLibrary;
    ForwardPipelineCreateOptions options;
    const scene_renderer::RenderSceneSource* sceneSource = nullptr;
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
    void InvalidateFrameInputs() noexcept override;

    [[nodiscard]] auto GetPersistentOutput() const noexcept
        -> std::optional<render::RenderOutputTexture> override;
    [[nodiscard]] auto GetPublishedSceneColor() const noexcept
        -> std::optional<render::RenderColorGraphBinding> override;
    [[nodiscard]] auto GetPublishedSceneDepth() const noexcept
        -> std::optional<render::RenderDepthGraphBinding> override;
    [[nodiscard]] auto GetPublishedDisplayColor() const noexcept
        -> std::optional<render::RenderColorGraphBinding> override;
    [[nodiscard]] auto GetFrameDiagnostics() const noexcept
        -> ForwardPipelineFrameDiagnostics override;

    [[nodiscard]] auto SetFrameSettings(ForwardPipelineFrameSettings settings)
        -> Result<void> override;
    [[nodiscard]] auto ConfigureOverlayPasses(render::RenderOverlaySetDesc overlaySet)
        -> Result<void> override;
    auto ClearOverlayPasses() -> Result<void> override;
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
    ForwardRenderPipelineInstance() noexcept = default;

    [[nodiscard]] auto EnsureTransientRuntime(rhi::FrameResourceContext frameResource)
        -> Result<void>;
    [[nodiscard]] auto ReleaseQueuedTransientResources() -> Result<void>;
    [[nodiscard]] auto PrepareGpuFrame(render::RenderFrameSerial serial) -> Result<void>;
    [[nodiscard]] auto AssembleFrameGraph(ForwardFrameGraphContext& context) -> Result<void>;
    [[nodiscard]] auto
    PreparePhysicalizedFrame(const frame_graph::FrameGraphPhysicalization& physicalization)
        -> Result<void>;
    void ClearFramePublication() noexcept;
    void DestroyOwners() noexcept;

    ForwardPipelineDeviceServices device_{};
    const scene_renderer::RenderSceneSource* sceneSource_ = nullptr;
    ForwardEnvironmentPolicy environmentPolicy_ =
        ForwardEnvironmentPolicy::RequireActiveEnvironment;
    bool preserveSceneDepth_ = false;
    std::unique_ptr<ForwardMaterialBindings> materialBindings_;
    std::unique_ptr<ForwardEnvironment> environment_;
    std::unique_ptr<ForwardGeometryPass> geometry_;
    std::unique_ptr<HdriSkyPass> sky_;
    std::unique_ptr<IndexedObjectMaskPass> objectMaskPass_;
    ForwardFrameTargetManager frameTargets_{};
    postprocess::PostChain postChain_{};
    std::unique_ptr<render_residency::RenderResidencyManager> residency_;
    std::vector<render::RenderOverlayPassDesc> overlayPasses_{};
    std::optional<ForwardPipelineFrameSettings> frameSettings_{};
    rhi::ClearColor clearColor_{};
    scene_renderer::RenderViewData currentViewData_{};
    render::RenderOutputId currentOutputId_{};
    std::optional<render::RenderExtent2D> preparedExtent_{};
    ForwardPipelineFrameDiagnostics frameDiagnostics_{};
    std::optional<rhi::FrameResourceContext> frameResource_;
    ForwardPipelineFrameStateMachine frameState_;
    std::optional<render::RenderFrameSerial> activeFrameSerial_;
    std::optional<render_transient_runtime::TransientResourcePool> transientPool_;
    std::optional<render_transient_runtime::GpuRuntimeLedgerSink> ledgerSink_;
    std::optional<rhi::GpuRetirementToken> queuedReleaseToken_;
    render::RenderFrameLifecycle* frameLifecycle_ = nullptr;
};

} // namespace duct::render_pipeline_forward
