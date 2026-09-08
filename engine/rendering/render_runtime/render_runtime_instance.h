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
#include <vector>

namespace duct::frame_graph {
class FrameGraph;
struct FrameGraphPhysicalization;
} // namespace duct::frame_graph

namespace duct::render {
class RenderFrameLifecycle;
} // namespace duct::render

namespace duct::render_runtime {

enum class RenderFrameInputState : std::uint8_t {
    NoActiveInputs = 0,
    AwaitingInputs,
    Consuming,
    Prepared,
    GraphBuilt,
    Failed,
};

struct RenderRuntimeCreateDesc {
    RenderRuntimeContext context{};
    const shader::ShaderLibrary& shaderLibrary;
    RenderRuntimeCreateOptions options{};
    render::RenderPipelineId pipelineId{};
    const RenderRuntimePipelineRegistry* pipelineRegistry = nullptr;
    render::RenderCapabilityReport capabilities{};
};

struct RenderRuntimeFrameGraphContext {
    frame_graph::FrameGraph& frameGraph;
    std::optional<rhi::FrameResourceContext> frameResource{};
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
                               render::FrameContext& frameContext, RenderViewRequest request)
        -> Result<void>;
    [[nodiscard]] auto BuildFrameGraph(const render::RenderFrameSnapshot& snapshot,
                                       render::FrameContext& frameContext,
                                       RenderRuntimeFrameGraphContext context) -> Result<void>;
    [[nodiscard]] auto EndFrame(render::RenderFrameSerial serial, bool submitted) -> Result<void>;
    void InvalidateFrameInputs() noexcept;

    void OnFramebufferResized(std::uint32_t width, std::uint32_t height);
    void Shutdown();

    [[nodiscard]] auto GetPersistentOutput() const noexcept
        -> std::optional<render::RenderOutputTexture>;
    [[nodiscard]] auto GetPublishedSceneColor() const noexcept
        -> std::optional<render::RenderColorGraphBinding>;
    [[nodiscard]] auto GetPublishedSceneDepth() const noexcept
        -> std::optional<render::RenderDepthGraphBinding>;
    [[nodiscard]] auto GetPublishedDisplayColor() const noexcept
        -> std::optional<render::RenderColorGraphBinding>;
    [[nodiscard]] auto GetFrameDiagnostics() const noexcept -> RenderRuntimeFrameDiagnostics;
    [[nodiscard]] auto ReadPublishedFrame(render::RenderFrameSerial serial) const
        -> Result<std::reference_wrapper<const scene_renderer::RenderSceneFrame>>;
    [[nodiscard]] auto InputState() const noexcept -> RenderFrameInputState;

    [[nodiscard]] auto ConfigureOverlayPasses(render::RenderOverlaySetDesc overlaySet)
        -> Result<void>;
    [[nodiscard]] auto ClearOverlayPasses() -> Result<void>;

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
    RenderRuntimeInstance(std::unique_ptr<scene_renderer::RenderSceneSource> sceneSource,
                          std::unique_ptr<render::RenderPipelineInstance> instance,
                          std::unique_ptr<RenderRuntimePipelineControls> controls,
                          render::RenderPipelineId pipelineId,
                          RuntimeCameraSource cameraSource) noexcept;

    void ClearInputSlot() noexcept;

    std::unique_ptr<scene_renderer::RenderSceneSource> sceneSource_;
    std::unique_ptr<render::RenderPipelineInstance> instance_;
    std::unique_ptr<RenderRuntimePipelineControls> controls_;
    render::RenderPipelineId pipelineId_;
    RuntimeCameraSource cameraSource_ = RuntimeCameraSource::EcsWorldCamera;
    render::RenderFrameLifecycle* lifecycle_ = nullptr;
    RenderFrameInputState inputState_ = RenderFrameInputState::NoActiveInputs;
    std::optional<render::RenderFrameSerial> transactionSerial_;
    std::optional<render::FrameToken> activeToken_;
    render::RenderFrameSerial activeSerial_{};
    render::RenderFrameKind activeFrameKind_ = render::RenderFrameKind::Scene;
    render::RenderOutputSetDesc activeOutputSet_{};
    bool consumedOutput_ = false;
};

} // namespace duct::render_runtime
