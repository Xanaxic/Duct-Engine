#include "product_render_frame_driver.h"

#include "engine/application/internal/application_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <optional>
#include <string>

namespace duct::app::product_render_runtime {

namespace {

static constexpr log::Category kLogCategory{"ProductRenderFrameDriver"};

void AbortLifecycle(IRenderFrameLifecyclePath* lifecyclePath,
                    render::RenderFrameAbortReason reason) {
    if (lifecyclePath == nullptr) {
        return;
    }
    auto abortResult = lifecyclePath->AbortRenderFrame(reason);
    if (abortResult.IsErr()) {
        DUCT_LOG_WARN(kLogCategory, "Render lifecycle abort failed: %s",
                      std::string(abortResult.GetMessage()).c_str());
    }
}

} // namespace

auto RenderOneFrame(Application& app) -> Result<void> {
    auto& impl = *app.impl_;
    if (!impl.rhiDevice_) {
        return Result<void>::Ok();
    }
    if (!impl.renderPath_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Product render frame requires an explicit render path");
    }

    auto context = impl.BuildEngineContext();
    auto* lifecyclePath = dynamic_cast<IRenderFrameLifecyclePath*>(impl.renderPath_.get());
    std::optional<RenderFrameResourceContext> renderFrameResource;
    if (lifecyclePath != nullptr) {
        auto lifecycleBegin = lifecyclePath->BeginRenderFrame(context);
        if (lifecycleBegin.IsErr()) {
            return Result<void>::Err(lifecycleBegin.GetError(),
                                     "Render lifecycle BeginFrame failed: " +
                                         std::string(lifecycleBegin.GetMessage()));
        }
    }

    auto tickResult = impl.renderPath_->Tick(context);
    if (tickResult.IsErr()) {
        AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
        return Result<void>::Err(tickResult.GetError(),
                                 "Render path '" + std::string(impl.renderPath_->Name()) +
                                     "' tick failed: " + std::string(tickResult.GetMessage()));
    }

    auto beginResult = impl.rhiDevice_->BeginFrame();
    if (beginResult.IsErr()) {
        AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::DeviceLost);
        return Result<void>::Err(beginResult.GetError(),
                                 "RHI BeginFrame failed: " + std::string(beginResult.GetMessage()));
    }

    auto rhiFrameContext = impl.rhiDevice_->GetFrameResourceContext();
    if (rhiFrameContext.IsErr()) {
        AbortLifecycle(lifecyclePath, rhiFrameContext.GetError() == ErrorCode::DeviceLost
                                          ? render::RenderFrameAbortReason::DeviceLost
                                          : render::RenderFrameAbortReason::ValidationFailed);
        impl.rhiDevice_->AbortFrame();
        return Result<void>::Err(rhiFrameContext.GetError(),
                                 "RHI frame resource context query failed: " +
                                     std::string(rhiFrameContext.GetMessage()));
    }
    const auto rhiFrame = rhiFrameContext.Unwrap();
    renderFrameResource = RenderFrameResourceContext{
        .frameSlot = rhiFrame.frameSlot,
        .framesInFlight = rhiFrame.framesInFlight,
        .frameSerial = rhiFrame.frameSerial,
    };

    if (lifecyclePath != nullptr) {
        auto bindFrameResource = lifecyclePath->BindFrameResourceContext(*renderFrameResource);
        if (bindFrameResource.IsErr()) {
            AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
            impl.rhiDevice_->AbortFrame();
            return Result<void>::Err(bindFrameResource.GetError(),
                                     "Render lifecycle frame resource binding failed: " +
                                         std::string(bindFrameResource.GetMessage()));
        }

        auto acquireResult = lifecyclePath->AcquireFrameOutputs(context);
        if (acquireResult.IsErr()) {
            AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
            impl.rhiDevice_->AbortFrame();
            return Result<void>::Err(acquireResult.GetError(),
                                     "Render lifecycle AcquireOutputs failed: " +
                                         std::string(acquireResult.GetMessage()));
        }
    }

    auto cmdListResult = impl.rhiDevice_->BeginCommandList();
    if (cmdListResult.IsErr()) {
        AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
        impl.rhiDevice_->AbortFrame();
        return Result<void>::Err(cmdListResult.GetError(),
                                 "RHI BeginCommandList failed: " +
                                     std::string(cmdListResult.GetMessage()));
    }
    auto* cmdList = cmdListResult.Unwrap();

    auto recBegin = cmdList->Begin();
    if (recBegin.IsErr()) {
        AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
        impl.rhiDevice_->AbortFrame();
        return Result<void>::Err(recBegin.GetError(), "CommandList::Begin failed: " +
                                                          std::string(recBegin.GetMessage()));
    }

    frame_graph::FrameGraph graph;
    if (lifecyclePath != nullptr) {
        auto graphBegin = lifecyclePath->BeginFrameGraphBuild(context);
        if (graphBegin.IsErr()) {
            AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
            impl.rhiDevice_->AbortFrame();
            return Result<void>::Err(graphBegin.GetError(),
                                     "Render lifecycle BeginGraphBuild failed: " +
                                         std::string(graphBegin.GetMessage()));
        }
    }
    RenderPathFrameContext frameContext{
        .engine = context,
        .frameGraph = graph,
        .renderFrameResource = renderFrameResource,
    };
    auto graphBuildResult = impl.renderPath_->BuildFrameGraph(frameContext);
    if (graphBuildResult.IsErr()) {
        AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
        impl.rhiDevice_->AbortFrame();
        return Result<void>::Err(
            graphBuildResult.GetError(),
            "Render path '" + std::string(impl.renderPath_->Name()) +
                "' graph build failed: " + std::string(graphBuildResult.GetMessage()));
    }

    auto compileResult = graph.Compile();
    if (compileResult.IsErr()) {
        AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
        impl.rhiDevice_->AbortFrame();
        return Result<void>::Err(compileResult.GetError(),
                                 "FrameGraph::Compile failed: " +
                                     std::string(compileResult.GetMessage()));
    }

    // RF-11.2D: neutral physicalization hook. When the render path implements
    // IRenderFramePhysicalizationPath, physicalize transient resources between Compile and
    // Execute. When not implemented, pass an empty physicalization (pre-RF-11.2D behaviour).
    auto* physicalizationPath =
        dynamic_cast<IRenderFramePhysicalizationPath*>(impl.renderPath_.get());
    frame_graph::FrameGraphPhysicalization physicalization;
    bool physicalizedThisFrame = false;
    if (physicalizationPath != nullptr && renderFrameResource.has_value()) {
        auto physicalizeResult =
            physicalizationPath->PhysicalizeFrameGraph(graph, *renderFrameResource);
        if (physicalizeResult.IsErr()) {
            AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
            impl.rhiDevice_->AbortFrame();
            return Result<void>::Err(
                physicalizeResult.GetError(),
                "FrameGraph physicalization failed: " +
                    std::string(physicalizeResult.GetMessage()));
        }
        physicalization = std::move(physicalizeResult).Unwrap();
        physicalizedThisFrame = true;
    }

    auto executeResult = graph.Execute(*impl.rhiDevice_, *cmdList, physicalization);
    if (executeResult.IsErr()) {
        if (physicalizedThisFrame && renderFrameResource.has_value()) {
            physicalizationPath->AbortPhysicalizedFrame(*renderFrameResource);
        }
        AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
        impl.rhiDevice_->AbortFrame();
        return Result<void>::Err(executeResult.GetError(),
                                 "FrameGraph::Execute failed: " +
                                     std::string(executeResult.GetMessage()));
    }

    auto recEnd = cmdList->End();
    if (recEnd.IsErr()) {
        AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
        impl.rhiDevice_->AbortFrame();
        return Result<void>::Err(recEnd.GetError(),
                                 "CommandList::End failed: " + std::string(recEnd.GetMessage()));
    }

    if (lifecyclePath != nullptr) {
        auto lifecycleSubmit = lifecyclePath->SubmitRenderFrame();
        if (lifecycleSubmit.IsErr()) {
            AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
            impl.rhiDevice_->AbortFrame();
            return Result<void>::Err(lifecycleSubmit.GetError(),
                                     "Render lifecycle Submit failed: " +
                                         std::string(lifecycleSubmit.GetMessage()));
        }
    }

    // Return physicalized transient resources to the pool after a successful lifecycle submit.
    // The slot's resources stay cached and become reusable only after GPU retirement.
    if (physicalizedThisFrame && renderFrameResource.has_value()) {
        physicalizationPath->SubmitPhysicalizedFrame(*renderFrameResource);
    }

    auto submitResult = impl.rhiDevice_->SubmitAndPresent(*cmdList);
    if (submitResult.IsErr()) {
        AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::DeviceLost);
        return Result<void>::Err(submitResult.GetError(),
                                 "RHI SubmitAndPresent failed: " +
                                     std::string(submitResult.GetMessage()));
    }

    if (lifecyclePath != nullptr) {
        auto presentResult = lifecyclePath->PresentRenderFrame();
        if (presentResult.IsErr()) {
            (void)lifecyclePath->RetireRenderFrame();
            return Result<void>::Err(presentResult.GetError(),
                                     "Render lifecycle Present failed: " +
                                         std::string(presentResult.GetMessage()));
        }
        auto retireResult = lifecyclePath->RetireRenderFrame();
        if (retireResult.IsErr()) {
            return Result<void>::Err(retireResult.GetError(),
                                     "Render lifecycle RetireFrame failed: " +
                                         std::string(retireResult.GetMessage()));
        }
    }

    return Result<void>::Ok();
}

} // namespace duct::app::product_render_runtime
