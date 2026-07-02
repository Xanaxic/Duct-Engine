#pragma once

#include "editor-app/app/launcher/project_launcher.h"

#include "engine/application/render_path.h"

#include <memory>
#include <string>

namespace duct::editor {

struct ProjectLauncherRenderPathDesc {
    ProjectLauncherDesc launcher;
    ProjectLauncherResult* result = nullptr;
};

class ProjectLauncherRenderPath final : public app::IRenderPath,
                                        public app::IRenderFrameLifecyclePath {
  public:
    [[nodiscard]] static auto Create(app::EngineContext& context, const std::string& shaderDir,
                                     ProjectLauncherRenderPathDesc desc)
        -> Result<std::unique_ptr<ProjectLauncherRenderPath>>;

    ProjectLauncherRenderPath() noexcept;
    ~ProjectLauncherRenderPath() override;

    ProjectLauncherRenderPath(const ProjectLauncherRenderPath&) = delete;
    auto operator=(const ProjectLauncherRenderPath&) -> ProjectLauncherRenderPath& = delete;

    [[nodiscard]] auto Name() const noexcept -> std::string_view override;
    auto Tick(app::EngineContext& engine) -> Result<void> override;
    auto BuildFrameGraph(app::RenderPathFrameContext& context) -> Result<void> override;
    void OnFramebufferResized(app::EngineContext& engine, std::uint32_t width,
                              std::uint32_t height) override;
    void Shutdown(app::EngineContext& engine) override;
    auto HandleEvent(app::EngineContext& engine, const platform::Event& event)
        -> Result<app::EventRouteResult> override;
    [[nodiscard]] auto BeginRenderFrame(app::EngineContext& engine) -> Result<void> override;
    [[nodiscard]] auto BindFrameResourceContext(app::RenderFrameResourceContext context)
        -> Result<void> override;
    [[nodiscard]] auto AcquireFrameOutputs(app::EngineContext& engine) -> Result<void> override;
    [[nodiscard]] auto BeginFrameGraphBuild(app::EngineContext& engine) -> Result<void> override;
    [[nodiscard]] auto AbortRenderFrame(render::RenderFrameAbortReason reason)
        -> Result<void> override;
    [[nodiscard]] auto
    AbortSubmittedRenderFrameWithoutGpuWork(render::RenderFrameAbortReason reason)
        -> Result<void> override;
    [[nodiscard]] auto NotifySubmittedRenderFrameDeviceLost(std::string_view message)
        -> Result<void> override;
    [[nodiscard]] auto SubmitRenderFrame() -> Result<void> override;
    [[nodiscard]] auto PresentRenderFrame() -> Result<void> override;
    [[nodiscard]] auto RetireRenderFrame() -> Result<void> override;
    [[nodiscard]] auto CurrentRenderFrameSlot() const -> Result<std::uint32_t> override;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor
