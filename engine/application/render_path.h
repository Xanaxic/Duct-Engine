#pragma once

#include "engine/application/engine_context.h"
#include "engine/core/error/result.h"
#include "engine/platform/event.h"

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

/// Result of routing a platform event through a render path.
/// Consumed means the event has been handled and must not propagate to
/// Input::ApplyEvent or gameplay systems.
/// PassThrough means the event was not consumed and should continue through
/// the normal application event processing chain.
enum class EventRouteResult : std::uint8_t {
    PassThrough = 0,
    Consumed = 1,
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

    /// Route a platform event before it reaches Input::ApplyEvent.
    ///
    /// Called by the game loop before Input::ApplyEvent for every event.
    /// Return Consumed to prevent the event from entering the global Input
    /// system and gameplay routing.  Return PassThrough to let normal
    /// processing continue.
    ///
    /// MUST NOT swallow Quit, WindowClose, or WindowFramebufferResize — those
    /// are system events that Application must always see.  An implementation
    /// that incorrectly returns Consumed for those events will be overridden by
    /// the game loop (see game_loop.cpp).
    ///
    /// Default implementation returns PassThrough, preserving existing runtime
    /// behaviour for all current render paths.
    virtual auto HandleEvent(EngineContext& engine,
                             const platform::Event& event) -> Result<EventRouteResult>;
};

} // namespace duct::app
