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

enum class Mode : std::uint8_t {
    Manual,
    Scripted,
};

enum class FailureInjection : std::uint8_t {
    None,
    PresentationTargetCreate,
    Resize,
    Present,
    Release,
};

struct Options {
    Mode mode = Mode::Manual;
    std::uint32_t scriptedCycles = 3;
    bool quitWhenScriptCompletes = false;
    FailureInjection initialFailureInjection = FailureInjection::None;
};

class RenderPath final : public app::IRenderPath,
                                       public app::ISupplementalPresentationPath,
                                       public app::IFrameLifecyclePath,
                                       public render::IFrameRetirementSubscriber {
  public:
    RenderPath() noexcept;
    ~RenderPath() override;

    RenderPath(const RenderPath&) = delete;
    auto operator=(const RenderPath&) -> RenderPath& = delete;

    [[nodiscard]] static auto Create(app::EngineContext& context, const std::string& shaderDir,
                                     Options options)
        -> Result<std::unique_ptr<RenderPath>>;

    // IRenderPath
    [[nodiscard]] auto Name() const noexcept -> std::string_view override;
    [[nodiscard]] auto Tick(app::EngineContext& engine) -> Result<void> override;
    [[nodiscard]] auto BuildFrameGraph(app::RenderPathFrameContext& context)
        -> Result<void> override;
    void OnFramebufferResized(app::EngineContext& engine, std::uint32_t width,
                              std::uint32_t height) override;
    void Shutdown(app::RenderPathShutdownContext context) override;
    [[nodiscard]] auto HandleEvent(app::EngineContext& engine, const platform::Event& event)
        -> Result<app::EventDisposition> override;
    [[nodiscard]] auto OnCloseRequested(app::EngineContext& engine, app::CloseRequestOrigin origin)
        -> Result<app::CloseDecision> override;

    // ISupplementalPresentationPath
    [[nodiscard]] bool OwnsSupplementalWindow(platform::WindowId window) const noexcept override;
    [[nodiscard]] auto CollectPresentationTargets(app::EngineContext& engine)
        -> Result<std::vector<rhi::PresentationTargetHandle>> override;
    [[nodiscard]] auto
    OnSupplementalFrameOutcome(app::EngineContext& engine,
                                          const app::SupplementalFrameOutcome& result)
        -> Result<void> override;
    [[nodiscard]] auto
    ServiceSupplementalRetirements(app::EngineContext& engine)
        -> Result<void> override;

    // IFrameLifecyclePath
    [[nodiscard]] auto BeginFrame(app::EngineContext& engine) -> Result<void> override;
    [[nodiscard]] auto BindFrameResourceContext(app::FrameResourceContext context)
        -> Result<void> override;
    [[nodiscard]] auto AcquireFrameOutputs(app::EngineContext& engine) -> Result<void> override;
    [[nodiscard]] auto BeginFrameGraphBuild(app::EngineContext& engine) -> Result<void> override;
    [[nodiscard]] auto AbortFrame(render::FrameAbortReason reason)
        -> Result<void> override;
    [[nodiscard]] auto AbortPreparedFrame(render::FrameAbortReason reason)
        -> Result<void> override;
    [[nodiscard]] auto NotifySubmittedFrameDeviceLost(std::string_view message)
        -> Result<void> override;
    [[nodiscard]] auto PrepareFrameSubmission() -> Result<void> override;
    [[nodiscard]] auto ConfirmFrameGpuSubmission() -> Result<void> override;
    [[nodiscard]] auto PresentFrame() -> Result<void> override;
    [[nodiscard]] auto RetireFrame() -> Result<void> override;
    [[nodiscard]] auto CurrentFrameSlot() const -> Result<std::uint32_t> override;

    // IFrameRetirementSubscriber
    void OnFrameSlotRetired(render::FrameSlot slot,
                            render::FrameSerial serial) override;
    void OnFrameSlotCanceled(render::FrameSlot slot,
                             render::FrameSerial serial) override;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

[[nodiscard]] auto MultiWindowLabModeName(Mode mode) noexcept -> const char*;
[[nodiscard]] auto
MultiWindowLabFailureInjectionName(FailureInjection injection) noexcept -> const
    char*;

} // namespace duct::multi_window_lab
