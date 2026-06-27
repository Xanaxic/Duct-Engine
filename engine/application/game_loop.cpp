#include "game_loop.h"
#include "application.h"
#include "engine/application/internal/application_internal.h"
#include "event_routing.h"

#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/core/profiler/profiler.h"
#include "engine/core/time/fixed_step_accumulator.h"
#include "engine/core/time/game_clock.h"
#include "engine/core/time/simulation_step.h"
#include "engine/ecs/world.h"
#include "engine/platform/event.h"
#include "engine/platform/input.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <chrono>
#include <optional>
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
    DUCT_LOG_INFO(kLogCategory, "Fixed simulation tick rate: %d Hz",
                  impl->config_.simulation.tickRate);

    while (!impl->shouldQuit_) {
        DUCT_PROFILE_SCOPE("Frame");

        // Poll platform events.
        auto pollResult = impl->platform_.PollEvents();
        if (pollResult.IsErr()) {
            DUCT_LOG_WARN(kLogCategory, "PollEvents error: %.*s",
                          static_cast<int>(pollResult.GetMessage().size()),
                          pollResult.GetMessage().data());
        }
        impl->input_.BeginFrame();

        for (const platform::Event& event : impl->platform_.GetEvents()) {
            auto context = impl->BuildEngineContext();
            auto decision = RouteEventDecision(event, impl->renderPath_.get(), context);

            if (decision.handleEventErrored) {
                DUCT_LOG_WARN(kLogCategory, "HandleEvent failed — treating as PassThrough");
            }

            // Only propagate to the global Input system when not consumed.
            if (decision.applyToInput) {
                impl->input_.ApplyEvent(event);
            }

            if (decision.requestQuit) {
                impl->shouldQuit_ = true;
            }

            // Notify RHI about framebuffer resize — always, regardless of consumed flag.
            if (event.type == platform::EventType::WindowFramebufferResize && impl->rhiDevice_) {
                auto w = event.data.windowFramebufferResize.width;
                auto h = event.data.windowFramebufferResize.height;
                if (w > 0 && h > 0) {
                    impl->rhiDevice_->OnFramebufferResize(w, h);
                    if (impl->renderPath_) {
                        impl->renderPath_->OnFramebufferResized(context, w, h);
                    }
                }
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
        const std::uint32_t simSteps = simAccumulator.Advance(frameDelta.scaledSeconds);
        // Hoisted: also used by the per-frame alpha publish below.
        ecs::World& world = impl->runtimeState_->world;
        if (simSteps > 0) {
            if (!impl->runtimeState_->simulationDomain) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Simulation domain is not initialized");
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
                                   std::string(execResult.GetMessage()).c_str());
                    return Result<void>::Err(execResult.GetError(),
                                             "Simulation domain step failed: " +
                                                 std::string(execResult.GetMessage()));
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
        // such as the viewport aspect ratio are known. See
        // engine/ecs/scheduler.h and docs/architecture/01-core/ecs-scheduler.md.

        // Skip rendering while the window is minimized.
        if (impl->window_.IsMinimized()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            continue;
        }

        // Render one frame.
        if (impl->rhiDevice_) {
            auto context = impl->BuildEngineContext();
            auto* lifecyclePath = dynamic_cast<IRenderFrameLifecyclePath*>(impl->renderPath_.get());
            std::optional<RenderFrameResourceContext> renderFrameResource;
            if (lifecyclePath != nullptr) {
                auto lifecycleBegin = lifecyclePath->BeginRenderFrame(context);
                if (lifecycleBegin.IsErr()) {
                    DUCT_LOG_WARN(kLogCategory, "Render lifecycle BeginFrame failed: %s",
                                  std::string(lifecycleBegin.GetMessage()).c_str());
                    continue;
                }
            }

            auto beginResult = impl->rhiDevice_->BeginFrame();
            if (beginResult.IsErr()) {
                DUCT_LOG_WARN(kLogCategory, "BeginFrame failed - skipping render");
                if (lifecyclePath != nullptr) {
                    (void)lifecyclePath->AbortRenderFrame(
                        render::RenderFrameAbortReason::DeviceLost);
                }
                continue;
            }

            auto rhiFrameContext = impl->rhiDevice_->GetFrameResourceContext();
            if (rhiFrameContext.IsErr()) {
                DUCT_LOG_WARN(kLogCategory,
                              "RHI frame resource context query failed - aborting frame: %s",
                              std::string(rhiFrameContext.GetMessage()).c_str());
                if (lifecyclePath != nullptr) {
                    (void)lifecyclePath->AbortRenderFrame(
                        rhiFrameContext.GetError() == ErrorCode::DeviceLost
                            ? render::RenderFrameAbortReason::DeviceLost
                            : render::RenderFrameAbortReason::ValidationFailed);
                }
                impl->rhiDevice_->AbortFrame();
                continue;
            }
            const auto rhiFrame = rhiFrameContext.Unwrap();
            renderFrameResource = RenderFrameResourceContext{
                .frameSlot = rhiFrame.frameSlot,
                .framesInFlight = rhiFrame.framesInFlight,
                .frameSerial = rhiFrame.frameSerial,
            };

            if (lifecyclePath != nullptr) {
                auto bindFrameResource =
                    lifecyclePath->BindFrameResourceContext(*renderFrameResource);
                if (bindFrameResource.IsErr()) {
                    DUCT_LOG_WARN(kLogCategory,
                                  "Render lifecycle frame resource binding failed: %s",
                                  std::string(bindFrameResource.GetMessage()).c_str());
                    (void)lifecyclePath->AbortRenderFrame(
                        render::RenderFrameAbortReason::ValidationFailed);
                    impl->rhiDevice_->AbortFrame();
                    continue;
                }

                auto acquireResult = lifecyclePath->AcquireFrameOutputs(context);
                if (acquireResult.IsErr()) {
                    DUCT_LOG_WARN(kLogCategory, "Render lifecycle AcquireOutputs failed: %s",
                                  std::string(acquireResult.GetMessage()).c_str());
                    (void)lifecyclePath->AbortRenderFrame(
                        render::RenderFrameAbortReason::ValidationFailed);
                    impl->rhiDevice_->AbortFrame();
                    continue;
                }
            }

            if (impl->renderPath_) {
                auto tickResult = impl->renderPath_->Tick(context);
                if (tickResult.IsErr()) {
                    DUCT_LOG_WARN(kLogCategory, "Render path '%s' tick failed - aborting frame: %s",
                                  std::string(impl->renderPath_->Name()).c_str(),
                                  std::string(tickResult.GetMessage()).c_str());
                    if (lifecyclePath != nullptr) {
                        (void)lifecyclePath->AbortRenderFrame(
                            render::RenderFrameAbortReason::ValidationFailed);
                    }
                    impl->rhiDevice_->AbortFrame();
                    continue;
                }

                auto cmdListResult = impl->rhiDevice_->BeginCommandList();
                if (cmdListResult.IsErr()) {
                    DUCT_LOG_WARN(kLogCategory, "BeginCommandList failed - aborting frame");
                    if (lifecyclePath != nullptr) {
                        (void)lifecyclePath->AbortRenderFrame(
                            render::RenderFrameAbortReason::ValidationFailed);
                    }
                    impl->rhiDevice_->AbortFrame();
                    continue;
                }
                auto* cmdList = cmdListResult.Unwrap();

                auto recBegin = cmdList->Begin();
                if (recBegin.IsErr()) {
                    DUCT_LOG_WARN(kLogCategory, "CommandList::Begin failed - aborting frame");
                    if (lifecyclePath != nullptr) {
                        (void)lifecyclePath->AbortRenderFrame(
                            render::RenderFrameAbortReason::ValidationFailed);
                    }
                    impl->rhiDevice_->AbortFrame();
                    continue;
                }

                frame_graph::FrameGraph graph;
                if (lifecyclePath != nullptr) {
                    auto graphBegin = lifecyclePath->BeginFrameGraphBuild(context);
                    if (graphBegin.IsErr()) {
                        DUCT_LOG_WARN(kLogCategory, "Render lifecycle BeginGraphBuild failed: %s",
                                      std::string(graphBegin.GetMessage()).c_str());
                        (void)lifecyclePath->AbortRenderFrame(
                            render::RenderFrameAbortReason::ValidationFailed);
                        impl->rhiDevice_->AbortFrame();
                        continue;
                    }
                }
                RenderPathFrameContext frameContext{
                    .engine = context,
                    .frameGraph = graph,
                    .renderFrameResource = renderFrameResource,
                };
                auto graphBuildResult = impl->renderPath_->BuildFrameGraph(frameContext);
                if (graphBuildResult.IsErr()) {
                    DUCT_LOG_WARN(kLogCategory,
                                  "Render path '%s' graph build failed - aborting frame: %s",
                                  std::string(impl->renderPath_->Name()).c_str(),
                                  std::string(graphBuildResult.GetMessage()).c_str());
                    if (lifecyclePath != nullptr) {
                        (void)lifecyclePath->AbortRenderFrame(
                            render::RenderFrameAbortReason::ValidationFailed);
                    }
                    impl->rhiDevice_->AbortFrame();
                    continue;
                }

                auto compileResult = graph.Compile();
                if (compileResult.IsErr()) {
                    DUCT_LOG_WARN(kLogCategory, "FrameGraph::Compile failed - aborting frame");
                    if (lifecyclePath != nullptr) {
                        (void)lifecyclePath->AbortRenderFrame(
                            render::RenderFrameAbortReason::ValidationFailed);
                    }
                    impl->rhiDevice_->AbortFrame();
                    continue;
                }

                auto executeResult = graph.Execute(*impl->rhiDevice_, *cmdList);
                if (executeResult.IsErr()) {
                    DUCT_LOG_WARN(kLogCategory, "FrameGraph::Execute failed - aborting frame");
                    if (lifecyclePath != nullptr) {
                        (void)lifecyclePath->AbortRenderFrame(
                            render::RenderFrameAbortReason::ValidationFailed);
                    }
                    impl->rhiDevice_->AbortFrame();
                    continue;
                }

                auto recEnd = cmdList->End();
                if (recEnd.IsErr()) {
                    DUCT_LOG_WARN(kLogCategory, "CommandList::End failed - aborting frame");
                    if (lifecyclePath != nullptr) {
                        (void)lifecyclePath->AbortRenderFrame(
                            render::RenderFrameAbortReason::ValidationFailed);
                    }
                    impl->rhiDevice_->AbortFrame();
                    continue;
                }

                if (lifecyclePath != nullptr) {
                    auto lifecycleSubmit = lifecyclePath->SubmitRenderFrame();
                    if (lifecycleSubmit.IsErr()) {
                        DUCT_LOG_WARN(kLogCategory, "Render lifecycle Submit failed: %s",
                                      std::string(lifecycleSubmit.GetMessage()).c_str());
                        (void)lifecyclePath->AbortRenderFrame(
                            render::RenderFrameAbortReason::ValidationFailed);
                        impl->rhiDevice_->AbortFrame();
                        continue;
                    }
                }

                auto submitResult = impl->rhiDevice_->SubmitAndPresent(*cmdList);
                if (submitResult.IsErr()) {
                    DUCT_LOG_WARN(kLogCategory, "SubmitAndPresent failed");
                    if (lifecyclePath != nullptr) {
                        (void)lifecyclePath->AbortRenderFrame(
                            render::RenderFrameAbortReason::DeviceLost);
                    }
                    continue;
                }

                if (lifecyclePath != nullptr) {
                    auto presentResult = lifecyclePath->PresentRenderFrame();
                    if (presentResult.IsErr()) {
                        DUCT_LOG_WARN(kLogCategory, "Render lifecycle Present failed: %s",
                                      std::string(presentResult.GetMessage()).c_str());
                        (void)lifecyclePath->RetireRenderFrame();
                        continue;
                    }
                    auto retireResult = lifecyclePath->RetireRenderFrame();
                    if (retireResult.IsErr()) {
                        DUCT_LOG_WARN(kLogCategory, "Render lifecycle RetireFrame failed: %s",
                                      std::string(retireResult.GetMessage()).c_str());
                    }
                }
            } else {
                // ── Clear path (Phase 0 compatibility) ────────────
                const auto& cc = impl->config_.rendering.clearColor;
                rhi::ClearColor color{cc.x, cc.y, cc.z, cc.w};
                auto presentResult = impl->rhiDevice_->ClearAndPresent(color);
                if (presentResult.IsErr()) {
                    DUCT_LOG_WARN(kLogCategory, "ClearAndPresent failed");
                }
            }
        }

        DUCT_PROFILE_FRAME();
    }

    DUCT_LOG_INFO(kLogCategory, "Game loop ended");
    return Result<void>::Ok();
}

} // namespace duct::app::game_loop
