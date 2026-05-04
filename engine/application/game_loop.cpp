#include "game_loop.h"
#include "application.h"
#include "application_internal.h"
#include "textured_quad_render_path.h"
#include "triangle_render_path.h"
#include "engine/rendering/scene_renderer/scene_render_path.h"

#include "engine/core/log/log.h"
#include "engine/core/profiler/profiler.h"
#include "engine/platform/event.h"
#include "engine/platform/input.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <chrono>
#include <thread>

namespace duct::app::game_loop {

static constexpr log::Category kLogCategory{"GameLoop"};

auto Run(Application& app) -> Result<void> {
    auto* impl = app.impl_.get();

    DUCT_LOG_INFO(kLogCategory, "Game loop started");

    while (!impl->shouldQuit_) {
        DUCT_PROFILE_SCOPE("Frame");

        // Poll platform events.
        impl->platform_.PollEvents();
        impl->input_.BeginFrame();

        for (const platform::Event& event : impl->platform_.GetEvents()) {
            impl->input_.ApplyEvent(event);

            if (event.type == platform::EventType::Quit ||
                event.type == platform::EventType::WindowClose) {
                impl->shouldQuit_ = true;
            }

            // Escape key requests shutdown.
            if (event.type == platform::EventType::KeyDown) {
                auto keyCode = static_cast<platform::KeyCode>(event.data.key.key);
                if (keyCode == platform::KeyCode::Escape) {
                    impl->shouldQuit_ = true;
                }
            }

            // Notify RHI about framebuffer resize.
            if (event.type == platform::EventType::WindowFramebufferResize && impl->rhiDevice_) {
                auto w = event.data.windowFramebufferResize.width;
                auto h = event.data.windowFramebufferResize.height;
                if (w > 0 && h > 0) {
                    impl->rhiDevice_->OnFramebufferResize(w, h);
                }
            }
        }

        if (impl->shouldQuit_) {
            break;
        }

        // Advance frame timing.
        impl->timer_.Tick();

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

            if (impl->useTexturedQuadPath_ && impl->texturedQuadPath_) {
                // ── Textured quad rendering path ───────────────────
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
                impl->texturedQuadPath_->BuildFrameGraph(graph);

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
            } else if (impl->useTrianglePath_ && impl->trianglePath_) {
                // ── Triangle rendering path ────────────────────────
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
                impl->trianglePath_->BuildFrameGraph(graph);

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
            } else if (impl->useScenePath_ && impl->scenePath_) {
                // ── Scene rendering path ────────────────────────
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
                impl->scenePath_->BuildFrameGraph(graph);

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
