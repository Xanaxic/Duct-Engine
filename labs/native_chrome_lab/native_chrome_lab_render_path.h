#pragma once

#include "engine/application/render_path.h"
#include "engine/platform/window_chrome.h"

#include <memory>
#include <string>
#include <string_view>

namespace duct::native_chrome_lab {

enum class NativeChromeLabMode {
    Native,
    Custom,
};

struct NativeChromeLabOptions {
    NativeChromeLabMode mode = NativeChromeLabMode::Custom;
    bool startDirty = false;
    bool dpiWarning = false;
};

[[nodiscard]] auto ToWindowChromeMode(NativeChromeLabMode mode) noexcept
    -> platform::WindowChromeMode;
[[nodiscard]] auto ToString(NativeChromeLabMode mode) noexcept -> std::string_view;

class NativeChromeLabRenderPath final : public app::IRenderPath {
  public:
    NativeChromeLabRenderPath() noexcept;
    ~NativeChromeLabRenderPath() override;

    NativeChromeLabRenderPath(const NativeChromeLabRenderPath&) = delete;
    auto operator=(const NativeChromeLabRenderPath&) -> NativeChromeLabRenderPath& = delete;

    [[nodiscard]] static auto Create(app::EngineContext& context, const std::string& shaderDir,
                                     const NativeChromeLabOptions& options)
        -> Result<std::unique_ptr<NativeChromeLabRenderPath>>;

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

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::native_chrome_lab
