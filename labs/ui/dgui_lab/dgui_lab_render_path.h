#pragma once

#include "engine/application/render_path.h"

#include <memory>
#include <string>

namespace duct::dgui_lab {

class DguiLabRenderPath final : public app::IRenderPath {
  public:
    DguiLabRenderPath() noexcept;
    ~DguiLabRenderPath() override;

    DguiLabRenderPath(const DguiLabRenderPath&) = delete;
    auto operator=(const DguiLabRenderPath&) -> DguiLabRenderPath& = delete;

    [[nodiscard]] static auto Create(app::EngineContext& context, const std::string& shaderDir)
        -> Result<std::unique_ptr<DguiLabRenderPath>>;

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

} // namespace duct::dgui_lab
