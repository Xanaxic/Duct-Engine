#pragma once

#include "engine/application/render_path.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_core/render_setup.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"

#include <memory>
#include <string>

namespace duct::app {

[[nodiscard]] auto BuildSceneProductRenderSetupDesc(EngineContext& context)
    -> Result<render::RenderSetupDesc>;

[[nodiscard]] auto ValidateSceneProductRenderSetup(EngineContext& context)
    -> Result<render::RenderSetupValidationReport>;

class AppSceneRenderPathAdapter final : public IRenderPath,
                                        public IRenderFrameLifecyclePath,
                                        public IRenderFramePhysicalizationPath {
  public:
    [[nodiscard]] static auto Create(EngineContext& context, const std::string& shaderDir)
        -> Result<std::unique_ptr<AppSceneRenderPathAdapter>>;

    AppSceneRenderPathAdapter() noexcept;
    ~AppSceneRenderPathAdapter() override;

    AppSceneRenderPathAdapter(const AppSceneRenderPathAdapter&) = delete;
    auto operator=(const AppSceneRenderPathAdapter&) -> AppSceneRenderPathAdapter& = delete;

    [[nodiscard]] auto Name() const noexcept -> std::string_view override;
    auto Tick(EngineContext& engine) -> Result<void> override;
    auto BuildFrameGraph(RenderPathFrameContext& context) -> Result<void> override;
    void OnFramebufferResized(EngineContext& engine, std::uint32_t width,
                              std::uint32_t height) override;
    void Shutdown(RenderPathShutdownContext context) override;

    [[nodiscard]] auto BeginRenderFrame(EngineContext& engine) -> Result<void> override;
    [[nodiscard]] auto BindFrameResourceContext(RenderFrameResourceContext context)
        -> Result<void> override;
    [[nodiscard]] auto AcquireFrameOutputs(EngineContext& engine) -> Result<void> override;
    [[nodiscard]] auto BeginFrameGraphBuild(EngineContext& engine) -> Result<void> override;
    [[nodiscard]] auto AbortRenderFrame(render::RenderFrameAbortReason reason)
        -> Result<void> override;
    [[nodiscard]] auto AbortPreparedRenderFrameWithoutGpuWork(render::RenderFrameAbortReason reason)
        -> Result<void> override;
    [[nodiscard]] auto NotifySubmittedRenderFrameDeviceLost(std::string_view message)
        -> Result<void> override;
    [[nodiscard]] auto PrepareRenderFrameSubmission() -> Result<void> override;
    [[nodiscard]] auto ConfirmRenderFrameGpuSubmission() -> Result<void> override;
    [[nodiscard]] auto PresentRenderFrame() -> Result<void> override;
    [[nodiscard]] auto RetireRenderFrame() -> Result<void> override;
    [[nodiscard]] auto CurrentRenderFrameSlot() const -> Result<std::uint32_t> override;

    // IRenderFramePhysicalizationPath
    [[nodiscard]] auto PhysicalizeFrameGraph(frame_graph::FrameGraph& graph,
                                             RenderFrameResourceContext frameResource,
                                             rhi::GpuRetirementToken rollbackToken)
        -> Result<frame_graph::FrameGraphPhysicalization> override;
    [[nodiscard]] auto SubmitPhysicalizedFrame(RenderFrameResourceContext frameResource,
                                               rhi::GpuRetirementToken token)
        -> Result<void> override;
    [[nodiscard]] auto AbortPhysicalizedFrame(RenderFrameResourceContext frameResource,
                                              rhi::GpuRetirementToken token,
                                              PhysicalizedFrameAbortReason reason)
        -> Result<void> override;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::app
