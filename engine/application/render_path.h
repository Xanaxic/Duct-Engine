#pragma once

#include "engine/application/engine_context.h"
#include "engine/core/error/result.h"
#include "engine/platform/event.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_core/render_runtime_contract.h"

#include <cstdint>
#include <optional>
#include <string_view>

namespace duct::frame_graph {
class FrameGraph;
} // namespace duct::frame_graph

namespace duct::app {

struct RenderFrameResourceContext {
    std::uint32_t frameSlot = 0;
    std::uint32_t framesInFlight = 0;
    std::uint64_t frameSerial = 0;
};

struct RenderPathFrameContext {
    EngineContext& engine;
    frame_graph::FrameGraph& frameGraph;
    // RF-02 migration seam: injected by the game loop from the active RHI frame
    // so app/editor passes never query RHIDevice::GetFrameResourceContext().
    std::optional<RenderFrameResourceContext> renderFrameResource;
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
    virtual auto HandleEvent(EngineContext& engine, const platform::Event& event)
        -> Result<EventRouteResult>;
};

class IRenderFrameLifecyclePath {
  public:
    virtual ~IRenderFrameLifecyclePath() = default;

    [[nodiscard]] virtual auto BeginRenderFrame(EngineContext& engine) -> Result<void> = 0;
    [[nodiscard]] virtual auto BindFrameResourceContext(RenderFrameResourceContext context)
        -> Result<void> = 0;
    [[nodiscard]] virtual auto AcquireFrameOutputs(EngineContext& engine) -> Result<void> = 0;
    [[nodiscard]] virtual auto BeginFrameGraphBuild(EngineContext& engine) -> Result<void> = 0;
    [[nodiscard]] virtual auto AbortRenderFrame(render::RenderFrameAbortReason reason)
        -> Result<void> = 0;
    [[nodiscard]] virtual auto SubmitRenderFrame() -> Result<void> = 0;
    [[nodiscard]] virtual auto PresentRenderFrame() -> Result<void> = 0;
    [[nodiscard]] virtual auto RetireRenderFrame() -> Result<void> = 0;
    [[nodiscard]] virtual auto CurrentRenderFrameSlot() const -> Result<std::uint32_t> = 0;
};

} // namespace duct::app
