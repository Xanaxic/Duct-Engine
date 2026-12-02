#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/render_core/frame_context.h"
#include "engine/rendering/render_core/render_capabilities.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_core/render_output_texture.h"
#include "engine/rendering/render_core/render_overlay.h"
#include "engine/rendering/render_runtime/render_runtime_pipeline_registry.h"
#include "engine/rendering/render_runtime/render_view_request.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/rendering/scene_renderer/render_scene_source.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_set>
#include <vector>

namespace duct::frame_graph {
class Graph;
struct Physicalization;
} // namespace duct::frame_graph

namespace duct::render {
class FrameLifecycle;
} // namespace duct::render

namespace duct::render_runtime {

enum class FrameInputState : std::uint8_t {
    NoActiveInputs = 0,
    AwaitingInputs,
    Consuming,
    Prepared,
    GraphBuilt,
    Failed,
};

struct CreateDesc {
    Context context{};
    const shader::Library& shaderLibrary;
    CreateOptions options{};
    render::PipelineId pipelineId{};
    const PipelineRegistry* pipelineRegistry = nullptr;
    render::CapabilityReport capabilities{};
    config::TemporalAntiAliasingConfig temporalAntiAliasing{};
};

struct FrameGraphContext {
    frame_graph::Graph& frameGraph;
    std::optional<rhi::FrameResourceContext> frameResource{};
    std::span<const rhi::AcquiredPresentationTarget> acquiredPresentationTargets{};
    std::span<const rhi::UnavailablePresentationTarget> unavailablePresentationTargets{};
    std::span<const rhi::FailedPresentationTargetAcquire> failedPresentationTargets{};
};

class Instance final {
  public:
    static auto Create(CreateDesc desc) -> Result<std::unique_ptr<Instance>>;

    // Owner-thread update. The current frame uses the settings captured in BeginFrame.
    void SetTemporalAntiAliasing(config::TemporalAntiAliasingConfig settings) noexcept;

    ~Instance();

    Instance(const Instance&) = delete;
    auto operator=(const Instance&) -> Instance& = delete;

    [[nodiscard]] auto PipelineId() const noexcept -> render::PipelineId;
    [[nodiscard]] auto AttachWorld(const scene_renderer::RenderSceneWorldDesc& desc)
        -> Result<render::WorldId>;
    [[nodiscard]] auto DetachWorld(render::WorldId id) -> Result<void>;
    [[nodiscard]] auto BeginFrame(const render::FrameSnapshot& snapshot,
                                  const render::FrameToken& frameToken) -> Result<void>;
    [[nodiscard]] auto Extract(const render::FrameSnapshot& snapshot,
                               render::FrameContext& frameContext,
                               std::vector<ViewRequest> requests, float deltaSeconds = 0.0F,
                               bool queueBatches = false) -> Result<void>;
    [[nodiscard]] auto BuildFrameGraph(const render::FrameSnapshot& snapshot,
                                       render::FrameContext& frameContext,
                                       FrameGraphContext context) -> Result<void>;
    [[nodiscard]] auto EndFrame(render::FrameSerial serial, bool submitted) -> Result<void>;
    void InvalidateFrameInputs() noexcept;

    void OnFramebufferResized(std::uint32_t width, std::uint32_t height);
    void Shutdown();

    [[nodiscard]] auto GetPersistentOutput(const render::OutputId& outputId) const noexcept
        -> std::optional<render::OutputTexture>;
    [[nodiscard]] auto GetPublishedSceneColor(const render::OutputId& outputId) const noexcept
        -> std::optional<render::ColorGraphBinding>;
    [[nodiscard]] auto GetPublishedSceneDepth(const render::OutputId& outputId) const noexcept
        -> std::optional<render::DepthGraphBinding>;
    [[nodiscard]] auto GetPublishedSceneViewNormal(const render::OutputId& outputId) const noexcept
        -> std::optional<render::GraphTextureBinding>;
    [[nodiscard]] auto GetPublishedDisplayColor(const render::OutputId& outputId) const noexcept
        -> std::optional<render::ColorGraphBinding>;
    [[nodiscard]] auto AcquireRayBuildMesh(resource::Handle<resource::MeshResource> handle)
        -> Result<render::RayBuildMeshLease>;
    [[nodiscard]] auto PrepareLightmap(resource::Handle<resource::LightmapResource> handle)
        -> Result<bool>;
    [[nodiscard]] auto GetMaterialStreamingMetrics() const noexcept
        -> render::MaterialStreamingMetrics;
    [[nodiscard]] auto GetFrameDiagnostics() const noexcept -> FrameDiagnostics;
    // After this frame's BuildFrameGraph attempt, until EndFrame. An unrequested output is absent.
    [[nodiscard]] auto GetOutputContent(const render::OutputId& outputId) const
        -> Result<std::optional<render::OutputContent>>;
    [[nodiscard]] auto ReadPublishedFrame(render::FrameSerial serial,
                                          const render::OutputId& outputId) const
        -> Result<std::reference_wrapper<const scene_renderer::RenderSceneFrame>>;
    [[nodiscard]] auto InputState() const noexcept -> FrameInputState;

    [[nodiscard]] auto ConfigureOverlayPasses(render::OverlaySetDesc overlaySet) -> Result<void>;
    [[nodiscard]] auto ClearOverlayPasses() -> Result<void>;

    [[nodiscard]] auto BindFrameLifecycle(render::FrameLifecycle& lifecycle) -> Result<void>;
    [[nodiscard]] auto PhysicalizeFrameGraph(frame_graph::Graph& graph,
                                             rhi::FrameResourceContext frameResource,
                                             rhi::GpuRetirementToken rollbackToken)
        -> Result<frame_graph::Physicalization>;
    [[nodiscard]] auto SubmitPhysicalizedFrame(rhi::FrameResourceContext frameResource,
                                               rhi::GpuRetirementToken token) -> Result<void>;
    [[nodiscard]] auto AbortPhysicalizedFrame(rhi::FrameResourceContext frameResource,
                                              rhi::GpuRetirementToken token) -> Result<void>;

  private:
    Instance(std::unique_ptr<scene_renderer::RenderSceneSource> sceneSource,
             std::unique_ptr<render::PipelineInstance> instance,
             std::unique_ptr<PipelineControls> controls, render::PipelineId pipelineId,
             config::TemporalAntiAliasingConfig temporalAntiAliasing) noexcept;

    void ClearInputSlot() noexcept;

    std::unique_ptr<scene_renderer::RenderSceneSource> sceneSource_;
    std::unique_ptr<render::PipelineInstance> instance_;
    std::unique_ptr<PipelineControls> controls_;
    render::PipelineId pipelineId_;
    config::TemporalAntiAliasingConfig temporalAntiAliasing_{};
    config::TemporalAntiAliasingConfig frameTemporalAntiAliasing_{};
    render::FrameLifecycle* lifecycle_ = nullptr;
    FrameInputState inputState_ = FrameInputState::NoActiveInputs;
    std::optional<render::FrameSerial> transactionSerial_;
    std::optional<render::FrameToken> activeToken_;
    render::FrameKind activeFrameKind_ = render::FrameKind::Scene;
    render::OutputSetDesc activeOutputSet_{};
    std::unordered_set<std::string> requestedOutputs_;
    std::optional<Error> frameFailure_;
    bool graphBuildAttempted_ = false;
};

} // namespace duct::render_runtime
