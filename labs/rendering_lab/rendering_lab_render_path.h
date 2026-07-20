#pragma once

#include "engine/application/render_path.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace duct::rendering_lab {

enum class RenderingLabScreen {
    ClearScreen,
    PbrMaterialSpheres,
    GridLinePipeline,
};

struct RenderingLabScreenDesc {
    RenderingLabScreen screen = RenderingLabScreen::ClearScreen;
    std::string_view name;
    std::string_view scope;
    rhi::ClearColor clearColor{};
};

[[nodiscard]] auto RenderingLabScreens() noexcept -> std::span<const RenderingLabScreenDesc>;
[[nodiscard]] auto FindRenderingLabScreen(RenderingLabScreen screen)
    -> Result<std::reference_wrapper<const RenderingLabScreenDesc>>;

class RenderingLabRenderPath final : public app::IRenderPath {
  public:
    RenderingLabRenderPath() noexcept;
    ~RenderingLabRenderPath() override;

    RenderingLabRenderPath(const RenderingLabRenderPath&) = delete;
    auto operator=(const RenderingLabRenderPath&) -> RenderingLabRenderPath& = delete;

    [[nodiscard]] static auto Create(app::EngineContext& context,
                                     const std::string& shaderDir)
        -> Result<std::unique_ptr<RenderingLabRenderPath>>;

    [[nodiscard]] auto Name() const noexcept -> std::string_view override;
    [[nodiscard]] auto Tick(app::EngineContext& engine) -> Result<void> override;
    [[nodiscard]] auto BuildFrameGraph(app::RenderPathFrameContext& context)
        -> Result<void> override;
    void OnFramebufferResized(app::EngineContext& engine, std::uint32_t width,
                              std::uint32_t height) override;
    void Shutdown(app::RenderPathShutdownContext context) override;

    [[nodiscard]] auto ActiveScreen() const noexcept -> RenderingLabScreen;
    [[nodiscard]] auto SetActiveScreen(RenderingLabScreen screen) -> Result<void>;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::rendering_lab
