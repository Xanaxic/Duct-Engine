#pragma once

#include "engine/application/render_path.h"

#include <memory>
#include <string>

namespace duct::ui_tool_shell_reference {

class UiToolShellReferenceRenderPath final : public app::IRenderPath {
  public:
    UiToolShellReferenceRenderPath() noexcept;
    ~UiToolShellReferenceRenderPath() override;

    UiToolShellReferenceRenderPath(const UiToolShellReferenceRenderPath&) = delete;
    auto operator=(const UiToolShellReferenceRenderPath&)
        -> UiToolShellReferenceRenderPath& = delete;

    [[nodiscard]] static auto Create(app::EngineContext& context, const std::string& shaderDir)
        -> Result<std::unique_ptr<UiToolShellReferenceRenderPath>>;

    [[nodiscard]] auto Name() const noexcept -> std::string_view override;
    [[nodiscard]] auto Tick(app::EngineContext& engine) -> Result<void> override;
    [[nodiscard]] auto BuildFrameGraph(app::RenderPathFrameContext& context)
        -> Result<void> override;
    void OnFramebufferResized(app::EngineContext& engine, std::uint32_t width,
                              std::uint32_t height) override;
    void Shutdown(app::EngineContext& engine) override;
    [[nodiscard]] auto HandleEvent(app::EngineContext& engine, const platform::Event& event)
        -> Result<app::EventRouteResult> override;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::ui_tool_shell_reference
