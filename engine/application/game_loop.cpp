#include "game_loop.h"
#include "application.h"
#include "engine/application/internal/application_internal.h"
#include "event_routing.h"
#include "product_render_frame_driver.h"
#include "window_resize_coalescer.h"

#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/core/profiler/profiler.h"
#include "engine/core/time/fixed_step_accumulator.h"
#include "engine/core/time/game_clock.h"
#include "engine/ecs/world.h"
#include "engine/platform/event.h"
#include "engine/platform/input.h"

#include <chrono>
#include <string>
#include <variant>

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
    WindowResizeCoalescer resizeCoordinator(impl->window_.Id());
    DUCT_LOG_INFO(kLogCategory, "Fixed simulation tick rate: %d Hz",
                  impl->config_.simulation.tickRate);

    const auto applyFramebufferExtent = [&](FramebufferExtent extent) -> Result<void> {
        if (impl->rhiDevice_ == nullptr) {
            return Result<void>::Ok();
        }
        auto targetResize = impl->rhiDevice_->NotifyPresentationTargetExtentChanged(
            impl->primaryPresentationTarget_, extent.width, extent.height);
        if (targetResize.IsErr()) {
            return duct::PropagateError(std::move(targetResize).TakeError(),
                                        "Primary presentation target extent update failed");
        }
        // Zero is presentation availability, not a new drawable size. Product surfaces retain
        // their last usable dimensions while the primary window is minimized.
        if (impl->renderPathRuntime_ && extent.width > 0 && extent.height > 0) {
            auto context = impl->BuildEngineContext();
            impl->renderPathRuntime_->Path().OnFramebufferResized(context, extent.width,
                                                                  extent.height);
        }
        return Result<void>::Ok();
    };

    const auto waitForLifecycleOpportunity = [&]() -> Result<void> {
        auto wait = impl->platform_.WaitForEvents(std::chrono::milliseconds(16));
        if (wait.IsErr()) {
            return duct::PropagateError(std::move(wait).TakeError(), "Platform event wait failed");
        }
        return Result<void>::Ok();
    };

    while (!impl->shouldQuit_) {
        const auto completedSerial =
            impl->currentFrameTiming_ ? impl->currentFrameTiming_->frameSerial : 0;
        const auto frameStartNs = impl->cpuScopeRecorder_
                                      ? impl->cpuScopeRecorder_->BeginFrame(completedSerial != 0)
                                      : platform::ReadMonotonicTimeNs();
        impl->latestCpuScopeTiming_.reset();
        if (impl->cpuScopeRecorder_ && completedSerial != 0)
            if (const auto scopes = impl->cpuScopeRecorder_->Latest())
                impl->latestCpuScopeTiming_ = CpuScopeFrameTiming{completedSerial, *scopes};
        if (impl->currentFrameTiming_ && impl->currentFrameTiming_->frameSerial != 0) {
            auto& previous = *impl->currentFrameTiming_;
            previous.intervalNs = frameStartNs - previous.startNs;
            impl->latestFrameTiming_ = previous;
        }
        impl->currentFrameTiming_ = FrameTiming{.startNs = frameStartNs};
        DUCT_PROFILE_SCOPE("Frame", profiler::Owner::Scene);

        const bool startupPending = impl->startupHandoff_.has_value();
        if (startupPending &&
            (impl->startupTransaction_ == nullptr || !impl->startupHandoffWriter_.has_value())) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Startup handoff state requires its transaction and gate writer",
                duct::ErrorSubsystem::Application);
        }
        if (startupPending && impl->startupTransaction_->PendingAbortReason().has_value()) {
            return Result<void>::Err(ErrorCode::OperationCancelled,
                                     "Startup cancellation was requested",
                                     duct::ErrorSubsystem::Application);
        }

        {
            DUCT_PROFILE_SCOPE("Input", profiler::Owner::Scene);
            auto pollResult = [&] {
                DUCT_PROFILE_SCOPE("Poll events", profiler::Owner::Scene);
                return impl->platform_.PollEvents();
            }();
            if (pollResult.IsErr()) {
                if (startupPending) {
                    return duct::PropagateError(std::move(pollResult).TakeError(),
                                                "Pre-ready platform event pump failed");
                }
                DUCT_LOG_WARN(kLogCategory, "PollEvents error: %.*s",
                              static_cast<int>(pollResult.GetError().Message().size()),
                              pollResult.GetError().Message().data());
            }

            if (!startupPending) {
                impl->input_.BeginFrame();
            }

            {
                DUCT_PROFILE_SCOPE("Input events", profiler::Owner::Scene);
                for (const platform::Event& event : impl->platform_.GetEvents()) {
                    resizeCoordinator.Observe(event);
                    auto context = impl->BuildEngineContext();
                    auto* renderPath =
                        impl->renderPathRuntime_ ? &impl->renderPathRuntime_->Path() : nullptr;
                    auto* supplementalPresentation =
                        impl->renderPathRuntime_
                            ? impl->renderPathRuntime_->SupplementalPresentation()
                            : nullptr;

                    if (startupPending) {
                        if (event.type == platform::EventType::Quit ||
                            (event.type == platform::EventType::WindowClose &&
                             event.windowId == context.primaryWindowId)) {
                            if (event.type == platform::EventType::Quit) {
                                impl->startupTransaction_->RequestOperatingSystemShutdown();
                            } else {
                                impl->startupTransaction_->RequestUserQuit();
                            }
                            return Result<void>::Err(
                                ErrorCode::OperationCancelled,
                                "Workspace quit before startup handoff completed",
                                duct::ErrorSubsystem::Application);
                        }

                        if (IsStartupLifecycleEvent(event.type)) {
                            auto routed = RouteApplicationEventDecision(
                                event, renderPath, supplementalPresentation, context);
                            if (routed.IsErr()) {
                                return duct::PropagateError(
                                    std::move(routed).TakeError(),
                                    "Pre-ready platform event ownership routing failed");
                            }
                            const auto decision = routed.Unwrap();
                            if (decision.handleEventErrored) {
                                DUCT_LOG_WARN(
                                    kLogCategory,
                                    "Pre-ready lifecycle HandleEvent failed; continuing: %s",
                                    decision.handleEventError.c_str());
                            }
                        }
                        continue;
                    }

                    auto routed = RouteApplicationEventDecision(event, renderPath,
                                                                supplementalPresentation, context);
                    if (routed.IsErr()) {
                        return duct::PropagateError(std::move(routed).TakeError(),
                                                    "Platform event ownership routing failed");
                    }
                    const auto decision = routed.Unwrap();
                    if (decision.handleEventErrored) {
                        DUCT_LOG_WARN(kLogCategory,
                                      "HandleEvent failed; treating as PassThrough: %s",
                                      decision.handleEventError.c_str());
                    }
                    if (decision.closeRequestErrored) {
                        DUCT_LOG_WARN(kLogCategory,
                                      "OnCloseRequested failed — proceeding with application quit");
                    }
                    if (decision.applyToInput) {
                        impl->input_.ApplyEvent(event);
                    }
                    if (decision.releasePrimaryInputForFocusLoss) {
                        impl->input_.ReleaseAllForFocusLoss();
                    }
                    if (decision.requestQuit) {
                        impl->shouldQuit_ = true;
                    }
                }
                resizeCoordinator.CompleteEventPump();
            }
        }

        if (resizeCoordinator.NeedsFramebufferExtentReconciliation()) {
            auto framebuffer = impl->window_.GetFramebufferSize();
            if (framebuffer.IsErr()) {
                return duct::PropagateError(std::move(framebuffer).TakeError(),
                                            "Restored framebuffer extent query failed");
            }
            const auto [width, height] = framebuffer.Unwrap();
            if (width > 0 && height > 0) {
                auto applied =
                    applyFramebufferExtent(FramebufferExtent{.width = width, .height = height});
                if (applied.IsErr()) {
                    return applied;
                }
                resizeCoordinator.ConfirmFramebufferExtentReconciled();
            }
        }

        if (auto extent = resizeCoordinator.TakeReadyExtent(WindowResizeCoalescer::Clock::now());
            extent.has_value()) {
            auto applied = applyFramebufferExtent(*extent);
            if (applied.IsErr()) {
                return applied;
            }
        }

        if (impl->shouldQuit_) {
            break;
        }

        auto playRequest = impl->runtimeState_->worlds.ApplyPlaySessionRequest(
            impl->renderPathRuntime_ ? &impl->renderPathRuntime_->Path() : nullptr);
        if (playRequest.IsErr()) {
            impl->runtimeState_->worlds.playSessionError = std::move(playRequest).TakeError();
            DUCT_LOG_ERROR_OBJECT(kLogCategory, *impl->runtimeState_->worlds.playSessionError);
        }

        // A placement or DPI change can occur before the corresponding event is delivered. During
        // startup, reconcile the primary target against the live framebuffer before every render.
        float rawFrameDelta = 0.0F;
        if (startupPending) {
            auto framebuffer = impl->window_.GetFramebufferSize();
            if (framebuffer.IsErr()) {
                return duct::PropagateError(std::move(framebuffer).TakeError(),
                                            "Pre-ready framebuffer extent query failed");
            }
            auto targetInfo =
                impl->rhiDevice_->GetPresentationTargetInfo(impl->primaryPresentationTarget_);
            if (targetInfo.IsErr()) {
                return duct::PropagateError(std::move(targetInfo).TakeError(),
                                            "Pre-ready presentation target query failed");
            }
            const auto [width, height] = framebuffer.Unwrap();
            const auto info = targetInfo.Unwrap();
            if (width > 0 && height > 0 && (info.width != width || info.height != height)) {
                auto applied =
                    applyFramebufferExtent(FramebufferExtent{.width = width, .height = height});
                if (applied.IsErr()) {
                    return applied;
                }
            }
        } else {
            rawFrameDelta = impl->timer_.Tick();
            const time::FrameDelta frameDelta = gameClock.Advance(rawFrameDelta);
            const std::uint32_t simSteps = resizeCoordinator.IsInteractiveResize()
                                               ? 0
                                               : simAccumulator.Advance(frameDelta.scaledSeconds);
            if (simSteps > 0) {
                const float fixedDt = simAccumulator.FixedDeltaSeconds();
                for (std::uint32_t step = 0; step < simSteps; ++step) {
                    DUCT_PROFILE_SCOPE("FixedUpdate", profiler::Owner::Scene);
                    if (auto execResult =
                            impl->runtimeState_->worlds.StepSimulation(fixedDt, simTick++);
                        execResult.IsErr()) {
                        DUCT_LOG_ERROR(kLogCategory, "Simulation domain step failed: %s",
                                       std::string(execResult.GetError().Message()).c_str());
                        return duct::PropagateError(std::move(execResult).TakeError(),
                                                    "Simulation domain step failed");
                    }
                }
            }
        }

        auto renderResult = product_render_runtime::RenderOneFrame(app, rawFrameDelta);
        if (renderResult.IsErr()) {
            return duct::PropagateError(std::move(renderResult).TakeError(),
                                        "Product render frame failed");
        }
        auto completion = std::move(renderResult).Unwrap();

        if (startupPending) {
            auto framebuffer = impl->window_.GetFramebufferSize();
            if (framebuffer.IsErr()) {
                return duct::PropagateError(std::move(framebuffer).TakeError(),
                                            "Post-present framebuffer extent query failed");
            }
            const auto [width, height] = framebuffer.Unwrap();
            auto visible = impl->window_.IsVisible();
            if (visible.IsErr()) {
                return duct::PropagateError(std::move(visible).TakeError(),
                                            "Startup window visibility query failed");
            }
            auto action = impl->startupHandoff_->ObserveFrame(
                completion, FramebufferExtent{.width = width, .height = height},
                resizeCoordinator.HasPendingExtent(), visible.Unwrap(),
                resizeCoordinator.EventPumpGeneration());
            if (action.IsErr()) {
                return Result<void>::Err(std::move(action).TakeError());
            }

            switch (action.Unwrap()) {
            case StartupHandoffAction::Continue:
                // Every non-qualifying startup frame is lifecycle-bound: this includes an
                // explicit not-present result, extent drift, pending resize, visibility lag, and
                // the required post-reveal event-pump boundary. Bound all of them so startup cannot
                // busy-spin while it waits for platform or presentation state to converge.
                if (auto waited = waitForLifecycleOpportunity(); waited.IsErr()) {
                    return waited;
                }
                break;
            case StartupHandoffAction::ShowWithoutActivation: {
                auto shown = impl->window_.Show(platform::WindowShowActivation::NoActivate);
                if (shown.IsErr()) {
                    return duct::PropagateError(std::move(shown).TakeError(),
                                                "Deferred workspace Show failed");
                }
                auto confirmed = impl->startupHandoff_->ConfirmShowAccepted(
                    resizeCoordinator.EventPumpGeneration());
                if (confirmed.IsErr()) {
                    return duct::PropagateError(std::move(confirmed).TakeError(),
                                                "Deferred workspace Show confirmation failed");
                }
                auto detail = impl->startupHandoffWriter_->UpdateGateDetail(
                    "Waiting for a stable post-show presentation");
                if (detail.IsErr()) {
                    return duct::PropagateError(std::move(detail).TakeError(),
                                                "Deferred workspace startup detail update failed");
                }
                break;
            }
            case StartupHandoffAction::NativeRevealObserved: {
                auto detail = impl->startupHandoffWriter_->UpdateGateDetail(
                    "Waiting for a stable post-native-reveal presentation");
                if (detail.IsErr()) {
                    return duct::PropagateError(std::move(detail).TakeError(),
                                                "Deferred workspace startup detail update failed");
                }
                if (auto waited = waitForLifecycleOpportunity(); waited.IsErr()) {
                    return waited;
                }
                break;
            }
            case StartupHandoffAction::MarkReady: {
                const bool activateAfterReady =
                    impl->startupHandoff_->Policy() ==
                    ApplicationInitialFramePolicy::ShowAfterFirstPresentedFrame;
                auto gateComplete = impl->startupHandoffWriter_->CompleteGate();
                if (gateComplete.IsErr()) {
                    return duct::PropagateError(std::move(gateComplete).TakeError(),
                                                "Startup handoff gate completion failed");
                }
                auto ready = impl->startupTransaction_->MarkReady();
                if (ready.IsErr()) {
                    return duct::PropagateError(std::move(ready).TakeError(),
                                                "Startup transaction Ready failed");
                }
                if (activateAfterReady) {
                    auto activated = impl->window_.Activate();
                    if (activated.IsErr()) {
                        DUCT_LOG_WARN(kLogCategory, "Workspace activation after Ready failed: %.*s",
                                      static_cast<int>(activated.GetError().Message().size()),
                                      activated.GetError().Message().data());
                    }
                }
                impl->startupHandoffWriter_.reset();
                impl->startupHandoff_.reset();
                impl->startupTransaction_.reset();
                impl->timer_.Reset();
                gameClock.Reset();
                simAccumulator.Reset();
                break;
            }
            }
        } else if (const auto* notPresented = std::get_if<FrameNotPresented>(&completion);
                   notPresented != nullptr && !notPresented->supplementalPresented) {
            // Idle-wait only when nothing was presented this frame. A supplemental target (for
            // example a tool window) that presented still paces the loop from its own present;
            // sleeping here would make the visible supplemental window wait on the hidden primary.
            auto waited = waitForLifecycleOpportunity();
            if (waited.IsErr()) {
                return waited;
            }
        }

        DUCT_PROFILE_FRAME();
    }

    DUCT_LOG_INFO(kLogCategory, "Game loop ended");
    return Result<void>::Ok();
}

} // namespace duct::app::game_loop
