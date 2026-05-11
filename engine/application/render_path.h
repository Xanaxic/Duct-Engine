#pragma once

#include "engine/application/engine_context.h"
#include "engine/core/error/result.h"

#include <cstdint>
#include <string_view>

namespace duct::frame_graph {
class FrameGraph;
} // namespace duct::frame_graph

namespace duct::app {

struct RenderPathFrameContext {
    EngineContext& engine;
    frame_graph::FrameGraph& frameGraph;
};

class IRenderPath {
  public:
    virtual ~IRenderPath() = default;

    [[nodiscard]] virtual auto Name() const noexcept -> std::string_view = 0;
    virtual auto Tick(EngineContext& engine) -> Result<void> = 0;
    virtual auto BuildFrameGraph(RenderPathFrameContext& context) -> Result<void> = 0;
    virtual void OnFramebufferResized(EngineContext& engine, std::uint32_t width,
                                      std::uint32_t height) = 0;
    virtual void Shutdown(EngineContext& engine) = 0;
};

} // namespace duct::app
