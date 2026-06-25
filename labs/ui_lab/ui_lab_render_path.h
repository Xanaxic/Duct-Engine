#pragma once

#include "engine/application/render_path.h"

#include <memory>
#include <string>

namespace duct::ui_lab {

class UiLabRenderPath final : public app::IRenderPath {
  public:
    UiLabRenderPath() noexcept;
    ~UiLabRenderPath() override;

    UiLabRenderPath(const UiLabRenderPath&) = delete;
    auto operator=(const UiLabRenderPath&) -> UiLabRenderPath& = delete;

    [[nodiscard]] static auto Create(app::EngineContext& context, const std::string& shaderDir)
        -> Result<std::unique_ptr<UiLabRenderPath>>;

    [[nodiscard]] auto Name() const noexcept -> std::string_view override;
    [[nodiscard]] auto Tick(app::EngineContext& engine) -> Result<void> override;
    [[nodiscard]] auto BuildFrameGraph(app::RenderPathFrameContext& context) -> Result<void> override;
    void OnFramebufferResized(app::EngineContext& engine, std::uint32_t width,
                              std::uint32_t height) override;
    void Shutdown(app::EngineContext& engine) override;
    [[nodiscard]] auto HandleEvent(app::EngineContext& engine, const platform::Event& event)
        -> Result<app::EventRouteResult> override;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::ui_lab
