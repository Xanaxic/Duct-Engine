#pragma once

#include "engine/application/render_path.h"
#include "engine/platform/window_chrome.h"

#include <memory>
#include <string>
#include <string_view>

namespace duct::native_chrome_lab {

enum class ChromeMode {
    Native,
    Custom,
};

struct Options {
    ChromeMode mode = ChromeMode::Custom;
    bool startDirty = false;
    bool dpiWarning = false;
};

[[nodiscard]] auto ToWindowChromeMode(ChromeMode mode) noexcept
    -> platform::WindowChromeMode;
[[nodiscard]] auto ToString(ChromeMode mode) noexcept -> std::string_view;

class RenderPath final : public app::IRenderPath {
  public:
    RenderPath() noexcept;
    ~RenderPath() override;

    RenderPath(const RenderPath&) = delete;
    auto operator=(const RenderPath&) -> RenderPath& = delete;

    [[nodiscard]] static auto Create(app::EngineContext& context, const std::string& shaderDir,
                                     const Options& options)
        -> Result<std::unique_ptr<RenderPath>>;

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

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::native_chrome_lab
