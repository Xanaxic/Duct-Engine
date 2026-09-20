#pragma once

#include "engine/application/render_path.h"

#include <optional>

namespace duct::tests {

// Successful no-work rendering with the interface's default event/close behavior. Tests with
// a specific event or presentation contract override only those operations.
class StubRenderPath : public app::IRenderPath {
  public:
    auto Name() const noexcept -> std::string_view override { return "test"; }
    auto Tick(app::EngineContext&) -> Result<void> override { return Result<void>::Ok(); }
    auto BuildFrameGraph(app::RenderPathFrameContext&) -> Result<void> override {
        return Result<void>::Ok();
    }
    void OnFramebufferResized(app::EngineContext&, std::uint32_t, std::uint32_t) override {}
    void Shutdown(app::RenderPathShutdownContext context) override {
        shutdownDisposition = context.disposition;
    }

    std::optional<app::RenderPathShutdownDisposition> shutdownDisposition;
};

} // namespace duct::tests
