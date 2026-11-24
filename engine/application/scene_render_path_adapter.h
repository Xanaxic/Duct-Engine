#pragma once

#include "engine/application/render_path.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_core/render_setup.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"

#include <memory>
#include <string>

namespace duct::app {

[[nodiscard]] auto BuildSceneRenderSetupDesc(EngineContext& context) -> Result<render::SetupDesc>;

[[nodiscard]] auto ValidateSceneRenderSetup(EngineContext& context)
    -> Result<render::SetupValidationReport>;

class SceneRenderPathAdapter final : public IRenderPath,
                                     public IFrameLifecyclePath,
                                     public IFramePhysicalizationPath {
  public:
    [[nodiscard]] static auto Create(EngineContext& context, const std::string& shaderDir,
                                     config::TemporalAntiAliasingConfig temporalAntiAliasing = {})
        -> Result<std::unique_ptr<SceneRenderPathAdapter>>;
    // Either a window swapchain or fixed viewport textures sharing the active scene camera.
    // The default product factory delegates to this same setup boundary.
    [[nodiscard]] static auto
    Create(EngineContext& context, const std::string& shaderDir, render::SetupDesc setupDesc,
           render_runtime::EnvironmentPolicy environmentPolicy =
               render_runtime::EnvironmentPolicy::RequireActiveEnvironment,
           config::TemporalAntiAliasingConfig temporalAntiAliasing = {})
        -> Result<std::unique_ptr<SceneRenderPathAdapter>>;

    SceneRenderPathAdapter() noexcept;
    ~SceneRenderPathAdapter() override;

    SceneRenderPathAdapter(const SceneRenderPathAdapter&) = delete;
    auto operator=(const SceneRenderPathAdapter&) -> SceneRenderPathAdapter& = delete;

    [[nodiscard]] auto Name() const noexcept -> std::string_view override;
    auto Tick(EngineContext& engine) -> Result<void> override;
    [[nodiscard]] auto AttachWorld(const scene_renderer::RenderSceneWorldDesc& desc)
        -> Result<render::WorldId> override;
    [[nodiscard]] auto DetachWorld(render::WorldId id) -> Result<void> override;
    auto BuildFrameGraph(RenderPathFrameContext& context) -> Result<void> override;
    void OnFramebufferResized(EngineContext& engine, std::uint32_t width,
                              std::uint32_t height) override;
    void Shutdown(RenderPathShutdownContext context) override;

    [[nodiscard]] auto BeginFrame(EngineContext& engine) -> Result<void> override;
    [[nodiscard]] auto BindFrameResourceContext(FrameResourceContext context)
        -> Result<void> override;
    [[nodiscard]] auto AcquireFrameOutputs(EngineContext& engine) -> Result<void> override;
    [[nodiscard]] auto BeginFrameGraphBuild(EngineContext& engine) -> Result<void> override;
    [[nodiscard]] auto AbortFrame(render::FrameAbortReason reason) -> Result<void> override;
    [[nodiscard]] auto AbortPreparedFrame(render::FrameAbortReason reason) -> Result<void> override;
    [[nodiscard]] auto NotifySubmittedFrameDeviceLost(std::string_view message)
        -> Result<void> override;
    [[nodiscard]] auto PrepareFrameSubmission() -> Result<void> override;
    [[nodiscard]] auto ConfirmFrameGpuSubmission() -> Result<void> override;
    [[nodiscard]] auto PresentFrame() -> Result<void> override;
    [[nodiscard]] auto RetireFrame() -> Result<void> override;
    [[nodiscard]] auto CurrentFrameSlot() const -> Result<std::uint32_t> override;

    // IFramePhysicalizationPath
    [[nodiscard]] auto PhysicalizeFrameGraph(frame_graph::Graph& graph,
                                             FrameResourceContext frameResource,
                                             rhi::GpuRetirementToken rollbackToken)
        -> Result<frame_graph::Physicalization> override;
    [[nodiscard]] auto SubmitPhysicalizedFrame(FrameResourceContext frameResource,
                                               rhi::GpuRetirementToken token)
        -> Result<void> override;
    [[nodiscard]] auto AbortPhysicalizedFrame(FrameResourceContext frameResource,
                                              rhi::GpuRetirementToken token)
        -> Result<void> override;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::app
