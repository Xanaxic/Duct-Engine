#include "game_loop.h"
#include "application.h"
#include "engine/application/internal/application_internal.h"
#include "event_routing.h"
#include "product_render_frame_driver.h"
#include "window_resize_coordinator.h"

#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/core/profiler/profiler.h"
#include "engine/core/time/fixed_step_accumulator.h"
#include "engine/core/time/game_clock.h"
#include "engine/core/time/simulation_step.h"
#include "engine/ecs/world.h"
#include "engine/platform/event.h"
#include "engine/platform/input.h"

#include <chrono>
#include <string>
#include <thread>

namespace duct::app::game_loop {

static constexpr log::Category kLogCategory{"GameLoop"};

auto Run(Application& app) -> Result<void> {
    auto* impl = app.impl_.get();

    DUCT_LOG_INFO(kLogCategory, "Game loop started");

    // Fixed-timestep simulation accumulator. Simulation systems step at the
    // configured tick rate; rendering stays variable-rate below. kMaxStepsPerFrame
    // bounds the spiral of death together with Timer's per-frame delta clamp.
    constexpr std::uint32_t kMaxStepsPerFrame = 5;
    time::GameClock gameClock;
    time::FixedStepAccumulator simAccumulator{static_cast<float>(impl->config_.simulation.tickRate),
                                              kMaxStepsPerFrame};
    std::uint64_t simTick = 0;
    WindowResizeCoordinator resizeCoordinator;
    DUCT_LOG_INFO(kLogCategory, "Fixed simulation tick rate: %d Hz",
                  impl->config_.simulation.tickRate);

    while (!impl->shouldQuit_) {
        DUCT_PROFILE_SCOPE("Frame");

        // Poll platform events.
        auto pollResult = impl->platform_.PollEvents();
        if (pollResult.IsErr()) {
            DUCT_LOG_WARN(kLogCategory, "PollEvents error: %.*s",
                          static_cast<int>(pollResult.GetError().Message().size()),
                          pollResult.GetError().Message().data());
        }
        impl->input_.BeginFrame();

        for (const platform::Event& event : impl->platform_.GetEvents()) {
            resizeCoordinator.Observe(event);
            auto context = impl->BuildEngineContext();
            auto* renderPath =
                impl->renderPathRuntime_ ? &impl->renderPathRuntime_->Path() : nullptr;
            auto decision = RouteEventDecision(event, renderPath, context);

            if (decision.handleEventErrored) {
                DUCT_LOG_WARN(kLogCategory, "HandleEvent failed — treating as PassThrough");
            }
            if (decision.closeRequestErrored) {
                DUCT_LOG_WARN(kLogCategory,
                              "OnCloseRequested failed — proceeding with application quit");
            }

            // Only propagate to the global Input system when not consumed.
            if (decision.applyToInput) {
                impl->input_.ApplyEvent(event);
            }

            if (decision.requestQuit) {
                impl->shouldQuit_ = true;
            }
        }

        if (auto extent = resizeCoordinator.TakeReadyExtent(WindowResizeCoordinator::Clock::now());
            extent.has_value() && impl->rhiDevice_) {
            auto context = impl->BuildEngineContext();
            impl->rhiDevice_->OnFramebufferResize(extent->width, extent->height);
            if (impl->renderPathRuntime_) {
                impl->renderPathRuntime_->Path().OnFramebufferResized(context, extent->width,
                                                                      extent->height);
            }
        }

        if (impl->shouldQuit_) {
            break;
        }

        // Advance frame timing.
        const float rawFrameDelta = impl->timer_.Tick();
        const time::FrameDelta frameDelta = gameClock.Advance(rawFrameDelta);

        // ── Fixed-timestep simulation ─────────────────────────────────────
        // Run fixed-timestep simulation systems at a fixed rate, decoupled from
        // the variable render rate. SimulationDomain owns fixed-step
        // SimulationStep publication and system error aggregation.
        const std::uint32_t simSteps = resizeCoordinator.IsInteractiveResize()
                                           ? 0
                                           : simAccumulator.Advance(frameDelta.scaledSeconds);
        // Hoisted: also used by the per-frame alpha publish below.
        ecs::World& world = impl->runtimeState_->world;
        if (simSteps > 0) {
            if (!impl->runtimeState_->simulationDomain) {
                return Result<void>::Err(ErrorCode::NotInitialized,
                                         "Simulation domain is not initialized",
                                         duct::ErrorSubsystem::Application);
            }
            const float fixedDt = simAccumulator.FixedDeltaSeconds();
            for (std::uint32_t step = 0; step < simSteps; ++step) {
                DUCT_PROFILE_SCOPE("FixedUpdate");
                // NOTE: interpolationAlpha is published per-frame below, OUTSIDE
                // this loop. It is a render-side blend factor and must not be
                // pinned to a value sampled mid-fixed-step.
                if (auto execResult =
                        impl->runtimeState_->simulationDomain->Step(fixedDt, simTick++);
                    execResult.IsErr()) {
                    // Simulation failures break the fixed-step contract. Propagate
                    // rather than hiding a partial authoritative state update.
                    DUCT_LOG_ERROR(kLogCategory, "Simulation domain step failed: %s",
                                   std::string(execResult.GetError().Message()).c_str());
                    return duct::PropagateError(std::move(execResult).TakeError(),
                                                "Simulation domain step failed");
                }
            }
        }

        // Publish render-side interpolation alpha every frame (NOT only when
        // simSteps > 0): a frame with zero fixed steps still renders and needs a
        // fresh [0,1) blend factor. Mutate in place via GetOrCreateSingleton so
        // tick/dt (last written by the domain above) survive — a bare SetSingleton
        // here would zero them. On a zero-step frame this still updates only alpha.
        {
            auto& simStep = world.GetOrCreateSingleton<time::SimulationStep>();
            simStep.interpolationAlpha = simAccumulator.InterpolationAlpha();
        }

        // Pre-render system execution (transform flush, camera/render-data
        // extraction) is now owned by the active render path's ECS Scheduler and
        // runs inside RenderPath::Tick(), at the point where render-time inputs
        // such as the viewport aspect ratio are known.

        // Skip rendering while the window is minimized. Query failure is a broken platform
        // lifecycle contract and must not be mistaken for an ordinary visible frame.
        auto minimizedResult = impl->window_.IsMinimized();
        if (minimizedResult.IsErr()) {
            return duct::PropagateError(std::move(minimizedResult).TakeError(),
                                        "Window minimized-state query failed");
        }
        if (minimizedResult.Unwrap()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            continue;
        }

        auto renderResult = product_render_runtime::RenderOneFrame(app);
        if (renderResult.IsErr()) {
            return duct::PropagateError(std::move(renderResult).TakeError(),
                                        "Product render frame failed");
        }

        DUCT_PROFILE_FRAME();
    }

    DUCT_LOG_INFO(kLogCategory, "Game loop ended");
    return Result<void>::Ok();
}

} // namespace duct::app::game_loop
