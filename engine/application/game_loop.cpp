#include "game_loop.h"
#include "application.h"
#include "engine/application/internal/application_internal.h"
#include "event_routing.h"

#include "engine/core/log/log.h"
#include "engine/core/profiler/profiler.h"
#include "engine/core/time/fixed_step_accumulator.h"
#include "engine/core/time/game_clock.h"
#include "engine/platform/event.h"
#include "engine/platform/input.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_types.h"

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
        // Run dt-consuming simulation systems (physics, gameplay) at a fixed
        // rate, decoupled from the variable render rate. None exist yet — this
        // is the seam they plug into.
        const std::uint32_t simSteps = simAccumulator.Advance(frameDelta.scaledSeconds);
        for (std::uint32_t step = 0; step < simSteps; ++step) {
            DUCT_PROFILE_SCOPE("FixedUpdate");
            // (no dt-consuming simulation systems registered yet)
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
            auto beginResult = impl->rhiDevice_->BeginFrame();
            if (beginResult.IsErr()) {
                DUCT_LOG_WARN(kLogCategory, "BeginFrame failed - skipping render");
                continue;
            }

            if (impl->renderPath_) {
                auto context = impl->BuildEngineContext();
                auto tickResult = impl->renderPath_->Tick(context);
                if (tickResult.IsErr()) {
                    DUCT_LOG_WARN(kLogCategory, "Render path '%s' tick failed - aborting frame: %s",
                                  std::string(impl->renderPath_->Name()).c_str(),
                                  std::string(tickResult.GetMessage()).c_str());
                    impl->rhiDevice_->AbortFrame();
                    continue;
                }

                auto cmdListResult = impl->rhiDevice_->BeginCommandList();
                if (cmdListResult.IsErr()) {
                    DUCT_LOG_WARN(kLogCategory, "BeginCommandList failed - aborting frame");
                    impl->rhiDevice_->AbortFrame();
                    continue;
                }
                auto* cmdList = cmdListResult.Unwrap();

                auto recBegin = cmdList->Begin();
                if (recBegin.IsErr()) {
                    DUCT_LOG_WARN(kLogCategory, "CommandList::Begin failed - aborting frame");
                    impl->rhiDevice_->AbortFrame();
                    continue;
                }

                frame_graph::FrameGraph graph;
                RenderPathFrameContext frameContext{.engine = context, .frameGraph = graph};
                auto graphBuildResult = impl->renderPath_->BuildFrameGraph(frameContext);
                if (graphBuildResult.IsErr()) {
                    DUCT_LOG_WARN(kLogCategory,
                                  "Render path '%s' graph build failed - aborting frame: %s",
                                  std::string(impl->renderPath_->Name()).c_str(),
                                  std::string(graphBuildResult.GetMessage()).c_str());
                    impl->rhiDevice_->AbortFrame();
                    continue;
                }

                auto compileResult = graph.Compile();
                if (compileResult.IsErr()) {
                    DUCT_LOG_WARN(kLogCategory, "FrameGraph::Compile failed - aborting frame");
                    impl->rhiDevice_->AbortFrame();
                    continue;
                }

                auto executeResult = graph.Execute(*impl->rhiDevice_, *cmdList);
                if (executeResult.IsErr()) {
                    DUCT_LOG_WARN(kLogCategory, "FrameGraph::Execute failed - aborting frame");
                    impl->rhiDevice_->AbortFrame();
                    continue;
                }

                auto recEnd = cmdList->End();
                if (recEnd.IsErr()) {
                    DUCT_LOG_WARN(kLogCategory, "CommandList::End failed - aborting frame");
                    impl->rhiDevice_->AbortFrame();
                    continue;
                }

                auto submitResult = impl->rhiDevice_->SubmitAndPresent(*cmdList);
                if (submitResult.IsErr()) {
                    DUCT_LOG_WARN(kLogCategory, "SubmitAndPresent failed");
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
