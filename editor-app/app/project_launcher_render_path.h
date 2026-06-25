#pragma once

#include "engine/application/render_path.h"

#include <memory>
#include <string>

namespace duct::editor {

struct ProjectLauncherRenderPathDesc {
    std::string startupError;
};

class ProjectLauncherRenderPath final : public duct::app::IRenderPath {
  public:
    [[nodiscard]] static auto Create(duct::app::EngineContext& context,
                                     const std::string& shaderDir,
                                     ProjectLauncherRenderPathDesc desc)
        -> duct::Result<std::unique_ptr<ProjectLauncherRenderPath>>;

    ProjectLauncherRenderPath() noexcept;
    ~ProjectLauncherRenderPath() override;

    ProjectLauncherRenderPath(const ProjectLauncherRenderPath&) = delete;
    auto operator=(const ProjectLauncherRenderPath&) -> ProjectLauncherRenderPath& = delete;

    [[nodiscard]] auto Name() const noexcept -> std::string_view override;
    auto Tick(duct::app::EngineContext& engine) -> duct::Result<void> override;
    auto BuildFrameGraph(duct::app::RenderPathFrameContext& context) -> duct::Result<void> override;
    void OnFramebufferResized(duct::app::EngineContext& engine, std::uint32_t width,
                              std::uint32_t height) override;
    void Shutdown(duct::app::EngineContext& engine) override;
    auto HandleEvent(duct::app::EngineContext& engine, const duct::platform::Event& event)
        -> duct::Result<duct::app::EventRouteResult> override;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor
