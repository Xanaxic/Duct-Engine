#pragma once

#include "engine/application/engine_context.h"
#include "engine/core/error/result.h"
#include "engine/platform/event.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_core/render_output_surface.h"
#include "engine/rendering/render_core/render_runtime_contract.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace duct::frame_graph {
class Graph;
struct Physicalization;
} // namespace duct::frame_graph

namespace duct::scene_renderer {
struct RenderSceneWorldDesc;
}

namespace duct::app {

struct FrameResourceContext {
    std::uint32_t frameSlot = 0;
    std::uint32_t framesInFlight = 0;
    std::uint64_t frameSerial = 0;
};

struct SwapchainResizeTransition {
    render::Extent2D snapshotExtent;
    render::Extent2D acquiredExtent;
};

struct RenderPathFrameContext {
    EngineContext& engine;
    frame_graph::Graph& frameGraph;
    // Injected by the game loop from the active RHI frame so app/editor passes
    // never query Device::GetFrameResourceContext().
    std::optional<FrameResourceContext> renderFrameResource;
    std::span<const rhi::AcquiredPresentationTarget> acquiredPresentationTargets{};
    std::span<const rhi::UnavailablePresentationTarget> unavailablePresentationTargets{};
    std::span<const rhi::FailedPresentationTargetAcquire> failedPresentationTargets{};
    // Issued before the RHI batch. Only for resources whose GPU use was never submitted.
    std::optional<rhi::GpuRetirementToken> unsubmittedRetirementToken;
    // Set instead of adding graph passes when acquisition replaced the snapshotted swapchain.
    std::optional<SwapchainResizeTransition> swapchainResizeTransition{};

    [[nodiscard]] auto
    FindAcquiredPresentationTarget(rhi::PresentationTargetHandle target) const noexcept
        -> const rhi::AcquiredPresentationTarget* {
        for (const auto& acquired : acquiredPresentationTargets) {
            if (acquired.target == target) {
                return &acquired;
            }
        }
        return nullptr;
    }
};

/// Result of routing a platform event through a render path.
/// Consumed means the event has been handled and must not propagate to
/// Input::ApplyEvent or gameplay systems.
/// PassThrough means the event was not consumed and should continue through
/// the normal application event processing chain.
/// InputOnly updates gameplay Input but suppresses default application actions such as Escape
/// shutdown. Close/Quit and other unconsumable system events retain their lifecycle behavior.
/// For an owned supplemental window, only key and mouse events may enter Input this way. Its
/// mouse local coordinates belong to that window; gameplay in relative mode must use deltas,
/// never treat those absolute positions as primary-window coordinates.
enum class EventDisposition : std::uint8_t {
    PassThrough = 0,
    Consumed = 1,
    InputOnly = 2,
};

enum class CloseDecision : std::uint8_t {
    Proceed = 0,
    Defer = 1,
};

/// Why the application is being asked to close. The operating-system shutdown origin means the OS
/// is tearing the process down and will not wait for interactive confirmation, so implementations
/// must not block on a user decision.
enum class CloseRequestOrigin : std::uint8_t {
    UserWindowClose,
    OperatingSystemShutdown,
};

/// Application-owned reason for tearing down a render path. This separates resource cleanup from
/// product persistence policy without exposing startup-transaction types below Application.
enum class RenderPathShutdownDisposition : std::uint8_t {
    NormalExit,
    StartupFailed,
    RuntimeFailure,
};

struct RenderPathShutdownContext {
    RenderPathShutdownContext(EngineContext& engineContext,
                              RenderPathShutdownDisposition shutdownDisposition) noexcept
        : engine(engineContext), disposition(shutdownDisposition) {}

    EngineContext& engine;
    RenderPathShutdownDisposition disposition;
};

class IRenderPath {
  public:
    virtual ~IRenderPath() = default;

    [[nodiscard]] virtual auto Name() const noexcept -> std::string_view = 0;
    virtual auto Tick(EngineContext& engine) -> Result<void> = 0;
    [[nodiscard]] virtual auto AttachWorld(const scene_renderer::RenderSceneWorldDesc& desc)
        -> Result<render::WorldId>;
    [[nodiscard]] virtual auto DetachWorld(render::WorldId id) -> Result<void>;
    /// Consume a frame-local failure reported by a successful Tick or BuildFrameGraph call.
    ///
    /// A returned diagnostic requests that the application abort the still-unsubmitted render
    /// lifecycle, report the error, and continue without presenting this frame. Implementations
    /// must stop work on that frame and leave their state safe for the normal abort cleanup.
    /// The application checks before graph compilation/submission; ordinary Result errors remain
    /// fatal to the current application run.
    [[nodiscard]] virtual auto TakeRecoverableFrameFailure() -> std::optional<Error>;
    virtual auto BuildFrameGraph(RenderPathFrameContext& context) -> Result<void> = 0;
    virtual void OnFramebufferResized(EngineContext& engine, std::uint32_t width,
                                      std::uint32_t height) = 0;
    virtual void Shutdown(RenderPathShutdownContext context) = 0;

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
        -> Result<EventDisposition>;

    /// Decide whether a user/application close request may quit immediately.
    ///
    /// Called only for close-like system events such as Quit and WindowClose.
    /// Return Proceed to preserve normal runtime behavior. Return Defer when
    /// the render path owns a product-level guard such as an editor dirty-close
    /// decision that must keep the application running.
    ///
    /// The origin distinguishes a user closing the window from an operating-system
    /// shutdown (EventType::Quit). An operating-system shutdown means the OS will not wait
    /// for interactive confirmation, so implementations must not open a modal dirty
    /// prompt; they may save best-effort and otherwise let the process exit.
    ///
    /// Implementations must not cache EngineContext or borrowed services from
    /// this callback. Default implementation returns Proceed.
    virtual auto OnCloseRequested(EngineContext& engine, CloseRequestOrigin origin)
        -> Result<CloseDecision>;
};

enum class FrameFailureKind { DeviceRemoved, SubmissionRejected, SubmissionUntrackable };

class IFrameLifecyclePath {
  public:
    virtual ~IFrameLifecyclePath() = default;
    // The original error is still owned by the transaction; cleanup errors are appended to it.
    virtual void AnnotateFrameFailure(Error&, FrameFailureKind) {}

    [[nodiscard]] virtual auto BeginFrame(EngineContext& engine) -> Result<void> = 0;
    [[nodiscard]] virtual auto BindFrameResourceContext(FrameResourceContext context)
        -> Result<void> = 0;
    [[nodiscard]] virtual auto AcquireFrameOutputs(EngineContext& engine) -> Result<void> = 0;
    [[nodiscard]] virtual auto BeginFrameGraphBuild(EngineContext& engine) -> Result<void> = 0;
    [[nodiscard]] virtual auto AbortFrame(render::FrameAbortReason reason) -> Result<void> = 0;
    [[nodiscard]] virtual auto AbortPreparedFrame(render::FrameAbortReason reason)
        -> Result<void> = 0;
    [[nodiscard]] virtual auto NotifySubmittedFrameDeviceLost(std::string_view message)
        -> Result<void> = 0;
    [[nodiscard]] virtual auto PrepareFrameSubmission() -> Result<void> = 0;
    [[nodiscard]] virtual auto ConfirmFrameGpuSubmission() -> Result<void> = 0;
    [[nodiscard]] virtual auto PresentFrame() -> Result<void> = 0;
    [[nodiscard]] virtual auto RetireFrame() -> Result<void> = 0;
    [[nodiscard]] virtual auto CurrentFrameSlot() const -> Result<std::uint32_t> = 0;
};

// Neutral physicalization hook. RenderPathRuntimeContract closes this capability at render-path
// creation time; the product frame driver never discovers it with RTTI. Managed paths that expose
// transient FrameGraph resources must select the physicalized service profile. Imported-only
// managed paths are rejected before Execute if their compiled graph requires physicalization.
//
// The concrete render runtime/pipeline owns the TransientResourcePool and the ledger sink. The
// application driver only supplies frame-resource context and GPU retirement tokens.
class IFramePhysicalizationPath {
  public:
    virtual ~IFramePhysicalizationPath() = default;

    // Physicalize the compiled FrameGraph's transient resources for this frame. Called after
    // FrameGraph::Compile() and before FrameGraph::Execute(). The returned physicalization is
    // passed to Execute by the driver.
    [[nodiscard]] virtual auto PhysicalizeFrameGraph(frame_graph::Graph& graph,
                                                     FrameResourceContext frameResource,
                                                     rhi::GpuRetirementToken rollbackToken)
        -> Result<frame_graph::Physicalization> = 0;

    // Bind the physicalized frame's transient ledger records to the submitted GPU progress token.
    // The slot's cached resources become reusable only after FrameLifecycle observes GPU
    // retirement for the frame serial.
    [[nodiscard]] virtual auto SubmitPhysicalizedFrame(FrameResourceContext frameResource,
                                                       rhi::GpuRetirementToken token)
        -> Result<void> = 0;

    // Roll back a physicalized frame that was never submitted (Execute failed or the frame was
    // aborted). Newly created resources are destroyed; reused pool slots are left intact.
    [[nodiscard]] virtual auto AbortPhysicalizedFrame(FrameResourceContext frameResource,
                                                      rhi::GpuRetirementToken token)
        -> Result<void> = 0;
};

} // namespace duct::app
