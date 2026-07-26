#pragma once

#include "engine/application/render_path.h"
#include "engine/application/supplemental_presentation_path.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace duct::multi_window_lab {

enum class MultiWindowLabMode : std::uint8_t {
    Manual,
    Scripted,
};

enum class MultiWindowLabFailureInjection : std::uint8_t {
    None,
    PresentationTargetCreate,
    Resize,
    Present,
    Release,
};

struct MultiWindowLabOptions {
    MultiWindowLabMode mode = MultiWindowLabMode::Manual;
    std::uint32_t scriptedCycles = 3;
    bool quitWhenScriptCompletes = false;
    MultiWindowLabFailureInjection initialFailureInjection = MultiWindowLabFailureInjection::None;
};

class MultiWindowLabRenderPath final : public app::IRenderPath,
                                       public app::ISupplementalPresentationPath,
                                       public app::IRenderFrameLifecyclePath,
                                       public render::IFrameRetirementSubscriber {
  public:
    MultiWindowLabRenderPath() noexcept;
    ~MultiWindowLabRenderPath() override;

    MultiWindowLabRenderPath(const MultiWindowLabRenderPath&) = delete;
    auto operator=(const MultiWindowLabRenderPath&) -> MultiWindowLabRenderPath& = delete;

    [[nodiscard]] static auto Create(app::EngineContext& context, const std::string& shaderDir,
                                     MultiWindowLabOptions options)
        -> Result<std::unique_ptr<MultiWindowLabRenderPath>>;

    // IRenderPath
    [[nodiscard]] auto Name() const noexcept -> std::string_view override;
    [[nodiscard]] auto Tick(app::EngineContext& engine) -> Result<void> override;
    [[nodiscard]] auto BuildFrameGraph(app::RenderPathFrameContext& context)
        -> Result<void> override;
    void OnFramebufferResized(app::EngineContext& engine, std::uint32_t width,
                              std::uint32_t height) override;
    void Shutdown(app::RenderPathShutdownContext context) override;
    [[nodiscard]] auto HandleEvent(app::EngineContext& engine, const platform::Event& event)
        -> Result<app::EventRouteResult> override;
    [[nodiscard]] auto OnCloseRequested(app::EngineContext& engine)
        -> Result<app::CloseDecision> override;

    // ISupplementalPresentationPath
    [[nodiscard]] bool OwnsSupplementalWindow(platform::WindowId window) const noexcept override;
    [[nodiscard]] auto CollectPresentationTargets(app::EngineContext& engine)
        -> Result<std::vector<rhi::PresentationTargetHandle>> override;
    [[nodiscard]] auto
    OnSupplementalPresentationFrameResult(app::EngineContext& engine,
                                          const app::SupplementalPresentationFrameResult& result)
        -> Result<void> override;
    [[nodiscard]] auto
    ServiceSupplementalPresentationRetirementsAtSafePoint(app::EngineContext& engine)
        -> Result<void> override;

    // IRenderFrameLifecyclePath
    [[nodiscard]] auto BeginRenderFrame(app::EngineContext& engine) -> Result<void> override;
    [[nodiscard]] auto BindFrameResourceContext(app::RenderFrameResourceContext context)
        -> Result<void> override;
    [[nodiscard]] auto AcquireFrameOutputs(app::EngineContext& engine) -> Result<void> override;
    [[nodiscard]] auto BeginFrameGraphBuild(app::EngineContext& engine) -> Result<void> override;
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

    // IFrameRetirementSubscriber
    void OnFrameSlotRetired(render::RenderFrameSlot slot,
                            render::RenderFrameSerial serial) override;
    void OnFrameSlotCanceled(render::RenderFrameSlot slot,
                             render::RenderFrameSerial serial) override;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

[[nodiscard]] auto MultiWindowLabModeName(MultiWindowLabMode mode) noexcept -> const char*;
[[nodiscard]] auto
MultiWindowLabFailureInjectionName(MultiWindowLabFailureInjection injection) noexcept -> const
    char*;

} // namespace duct::multi_window_lab
