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

enum class Screen {
    ClearScreen,
    PbrMaterialSpheres,
    GridLinePipeline,
};

struct ScreenDesc {
    Screen screen = Screen::ClearScreen;
    std::string_view name;
    std::string_view scope;
    rhi::ClearColor clearColor{};
};

[[nodiscard]] auto Screens() noexcept -> std::span<const ScreenDesc>;
[[nodiscard]] auto FindScreen(Screen screen)
    -> Result<std::reference_wrapper<const ScreenDesc>>;

class RenderPath final : public app::IRenderPath {
  public:
    RenderPath() noexcept;
    ~RenderPath() override;

    RenderPath(const RenderPath&) = delete;
    auto operator=(const RenderPath&) -> RenderPath& = delete;

    [[nodiscard]] static auto Create(app::EngineContext& context,
                                     const std::string& shaderDir)
        -> Result<std::unique_ptr<RenderPath>>;

    [[nodiscard]] auto Name() const noexcept -> std::string_view override;
    [[nodiscard]] auto Tick(app::EngineContext& engine) -> Result<void> override;
    [[nodiscard]] auto BuildFrameGraph(app::RenderPathFrameContext& context)
        -> Result<void> override;
    void OnFramebufferResized(app::EngineContext& engine, std::uint32_t width,
                              std::uint32_t height) override;
    void Shutdown(app::RenderPathShutdownContext context) override;

    [[nodiscard]] auto ActiveScreen() const noexcept -> Screen;
    [[nodiscard]] auto SetActiveScreen(Screen screen) -> Result<void>;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::rendering_lab
