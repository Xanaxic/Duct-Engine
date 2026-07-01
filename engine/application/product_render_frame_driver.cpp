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

[[nodiscard]] auto HasPhysicalizedTransientResources(
    const frame_graph::FrameGraphPhysicalization& physicalization) noexcept -> bool {
    return !physicalization.textureHandles.empty() || !physicalization.bufferHandles.empty() ||
           !physicalization.aliasBarriers.empty() || !physicalization.aliasHazards.empty();
}

[[nodiscard]] auto IssueAlreadyCompletedToken(rhi::RHIDevice& device, const char* debugName)
    -> Result<rhi::GpuRetirementToken> {
    return device.IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
        rhi::GpuQueueClass::Graphics, debugName);
}

[[nodiscard]] auto BuildSubmittedFrameToken(rhi::RHIDevice& device,
                                            RenderFrameResourceContext frameResource,
                                            rhi::GpuProgressValue progressBeforeSubmit)
    -> Result<rhi::GpuRetirementToken> {
    auto progress = device.GetLastSubmittedGpuProgress();
    if (!progress.IsValid() || progress <= progressBeforeSubmit) {
        return Result<rhi::GpuRetirementToken>::Err(
            ErrorCode::InvalidData,
            "RHI did not report new submitted GPU progress for the physicalized frame");
    }
    return Result<rhi::GpuRetirementToken>::Ok(rhi::GpuRetirementToken{
        .queue = rhi::GpuQueueClass::Graphics,
        .progress = progress,
        .frameSerial = frameResource.frameSerial,
    });
}

[[nodiscard]] auto AbortPhysicalizedNeverSubmitted(
    IRenderFramePhysicalizationPath* physicalizationPath, rhi::RHIDevice& device,
    std::optional<RenderFrameResourceContext> frameResource, bool physicalizedThisFrame,
    PhysicalizedFrameAbortReason reason, const char* tokenDebugName) -> Result<void> {
    if (!physicalizedThisFrame || physicalizationPath == nullptr || !frameResource.has_value()) {
        return Result<void>::Ok();
    }
    auto token = IssueAlreadyCompletedToken(device, tokenDebugName);
    if (token.IsErr()) {
        return Result<void>::Err(token.GetError(),
                                 "Physicalized frame abort token creation failed: " +
                                     std::string(token.GetMessage()));
    }
    return physicalizationPath->AbortPhysicalizedFrame(*frameResource, token.Unwrap(), reason);
}

[[nodiscard]] auto AbortSubmittedLifecycleWithoutGpuWork(IRenderFrameLifecyclePath* lifecyclePath,
                                                         render::RenderFrameAbortReason reason)
    -> Result<void> {
    if (lifecyclePath == nullptr) {
        return Result<void>::Ok();
    }
    return lifecyclePath->AbortSubmittedRenderFrameWithoutGpuWork(reason);
}

[[nodiscard]] auto NotifySubmittedLifecycleDeviceLost(IRenderFrameLifecyclePath* lifecyclePath,
                                                      std::string message) -> Result<void> {
    if (lifecyclePath == nullptr) {
        return Result<void>::Ok();
    }
    return lifecyclePath->NotifySubmittedRenderFrameDeviceLost(message);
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
    auto* physicalizationPath =
        dynamic_cast<IRenderFramePhysicalizationPath*>(impl.renderPath_.get());
    std::optional<RenderFrameResourceContext> renderFrameResource;
    std::optional<rhi::GpuRetirementToken> physicalizeRollbackToken;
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

    if (physicalizationPath != nullptr) {
        auto rollbackToken =
            IssueAlreadyCompletedToken(*impl.rhiDevice_, "physicalized_frame_rollback");
        if (rollbackToken.IsErr()) {
            AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
            return Result<void>::Err(
                rollbackToken.GetError(),
                "Physicalized frame rollback token creation failed before RHI BeginFrame: " +
                    std::string(rollbackToken.GetMessage()));
        }
        physicalizeRollbackToken = rollbackToken.Unwrap();
    }

    auto beginResult = impl.rhiDevice_->BeginFrame();
    if (beginResult.IsErr()) {
        AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::DeviceLost);
        return Result<void>::Err(beginResult.GetError(),
                                 "RHI BeginFrame failed: " + std::string(beginResult.GetMessage()));
    }

    auto rhiFrameContext = impl.rhiDevice_->GetFrameResourceContext();
    if (rhiFrameContext.IsErr()) {
        impl.rhiDevice_->AbortFrame();
        AbortLifecycle(lifecyclePath, rhiFrameContext.GetError() == ErrorCode::DeviceLost
                                          ? render::RenderFrameAbortReason::DeviceLost
                                          : render::RenderFrameAbortReason::ValidationFailed);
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
            impl.rhiDevice_->AbortFrame();
            AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
            return Result<void>::Err(bindFrameResource.GetError(),
                                     "Render lifecycle frame resource binding failed: " +
                                         std::string(bindFrameResource.GetMessage()));
        }

        auto acquireResult = lifecyclePath->AcquireFrameOutputs(context);
        if (acquireResult.IsErr()) {
            impl.rhiDevice_->AbortFrame();
            AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
            return Result<void>::Err(acquireResult.GetError(),
                                     "Render lifecycle AcquireOutputs failed: " +
                                         std::string(acquireResult.GetMessage()));
        }
    }

    auto cmdListResult = impl.rhiDevice_->BeginCommandList();
    if (cmdListResult.IsErr()) {
        impl.rhiDevice_->AbortFrame();
        AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
        return Result<void>::Err(cmdListResult.GetError(),
                                 "RHI BeginCommandList failed: " +
                                     std::string(cmdListResult.GetMessage()));
    }
    auto* cmdList = cmdListResult.Unwrap();

    auto recBegin = cmdList->Begin();
    if (recBegin.IsErr()) {
        impl.rhiDevice_->AbortFrame();
        AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
        return Result<void>::Err(recBegin.GetError(), "CommandList::Begin failed: " +
                                                          std::string(recBegin.GetMessage()));
    }

    frame_graph::FrameGraph graph;
    if (lifecyclePath != nullptr) {
        auto graphBegin = lifecyclePath->BeginFrameGraphBuild(context);
        if (graphBegin.IsErr()) {
            impl.rhiDevice_->AbortFrame();
            AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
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
        impl.rhiDevice_->AbortFrame();
        AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
        return Result<void>::Err(
            graphBuildResult.GetError(),
            "Render path '" + std::string(impl.renderPath_->Name()) +
                "' graph build failed: " + std::string(graphBuildResult.GetMessage()));
    }

    auto compileResult = graph.Compile();
    if (compileResult.IsErr()) {
        impl.rhiDevice_->AbortFrame();
        AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
        return Result<void>::Err(compileResult.GetError(),
                                 "FrameGraph::Compile failed: " +
                                     std::string(compileResult.GetMessage()));
    }

    frame_graph::FrameGraphPhysicalization physicalization;
    bool physicalizedThisFrame = false;
    if (physicalizationPath != nullptr && renderFrameResource.has_value()) {
        if (!physicalizeRollbackToken.has_value()) {
            impl.rhiDevice_->AbortFrame();
            AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Physicalized frame rollback token was not created before RHI BeginFrame");
        }
        auto physicalizeResult = physicalizationPath->PhysicalizeFrameGraph(
            graph, *renderFrameResource, *physicalizeRollbackToken);
        if (physicalizeResult.IsErr()) {
            impl.rhiDevice_->AbortFrame();
            AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
            return Result<void>::Err(physicalizeResult.GetError(),
                                     "FrameGraph physicalization failed: " +
                                         std::string(physicalizeResult.GetMessage()));
        }
        physicalization = std::move(physicalizeResult).Unwrap();
        physicalizedThisFrame = HasPhysicalizedTransientResources(physicalization);
    }

    auto executeResult = graph.Execute(*impl.rhiDevice_, *cmdList, physicalization);
    if (executeResult.IsErr()) {
        impl.rhiDevice_->AbortFrame();
        auto physicalizedAbort = AbortPhysicalizedNeverSubmitted(
            physicalizationPath, *impl.rhiDevice_, renderFrameResource, physicalizedThisFrame,
            PhysicalizedFrameAbortReason::ExecuteFailed, "physicalized_execute_failed");
        if (physicalizedAbort.IsErr()) {
            AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
            return Result<void>::Err(
                physicalizedAbort.GetError(),
                "FrameGraph::Execute failed, then physicalized frame abort failed: " +
                    std::string(physicalizedAbort.GetMessage()) +
                    "; execute error: " + std::string(executeResult.GetMessage()));
        }
        AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
        return Result<void>::Err(executeResult.GetError(),
                                 "FrameGraph::Execute failed: " +
                                     std::string(executeResult.GetMessage()));
    }

    auto recEnd = cmdList->End();
    if (recEnd.IsErr()) {
        impl.rhiDevice_->AbortFrame();
        auto physicalizedAbort = AbortPhysicalizedNeverSubmitted(
            physicalizationPath, *impl.rhiDevice_, renderFrameResource, physicalizedThisFrame,
            PhysicalizedFrameAbortReason::CommandRecordingFailed,
            "physicalized_command_end_failed");
        if (physicalizedAbort.IsErr()) {
            AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
            return Result<void>::Err(
                physicalizedAbort.GetError(),
                "CommandList::End failed, then physicalized frame abort failed: " +
                    std::string(physicalizedAbort.GetMessage()) +
                    "; command error: " + std::string(recEnd.GetMessage()));
        }
        AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
        return Result<void>::Err(recEnd.GetError(),
                                 "CommandList::End failed: " + std::string(recEnd.GetMessage()));
    }

    if (lifecyclePath != nullptr) {
        auto lifecycleSubmit = lifecyclePath->SubmitRenderFrame();
        if (lifecycleSubmit.IsErr()) {
            impl.rhiDevice_->AbortFrame();
            auto physicalizedAbort = AbortPhysicalizedNeverSubmitted(
                physicalizationPath, *impl.rhiDevice_, renderFrameResource, physicalizedThisFrame,
                PhysicalizedFrameAbortReason::LifecycleSubmitFailed,
                "physicalized_lifecycle_submit_failed");
            if (physicalizedAbort.IsErr()) {
                AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
                return Result<void>::Err(
                    physicalizedAbort.GetError(),
                    "Render lifecycle Submit failed, then physicalized frame abort failed: " +
                        std::string(physicalizedAbort.GetMessage()) +
                        "; lifecycle error: " + std::string(lifecycleSubmit.GetMessage()));
            }
            AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
            return Result<void>::Err(lifecycleSubmit.GetError(),
                                     "Render lifecycle Submit failed: " +
                                         std::string(lifecycleSubmit.GetMessage()));
        }
    }

    const auto progressBeforeSubmit = impl.rhiDevice_->GetLastSubmittedGpuProgress();
    auto submitResult = impl.rhiDevice_->SubmitAndPresent(*cmdList);
    if (submitResult.IsErr()) {
        auto submittedToken =
            renderFrameResource.has_value()
                ? BuildSubmittedFrameToken(*impl.rhiDevice_, *renderFrameResource,
                                           progressBeforeSubmit)
                : Result<rhi::GpuRetirementToken>::Err(
                      ErrorCode::InvalidData,
                      "RHI submit failed before a render frame resource was bound");
        if (physicalizedThisFrame && physicalizationPath != nullptr &&
            renderFrameResource.has_value()) {
            if (submittedToken.IsOk()) {
                auto physicalizedSubmit = physicalizationPath->SubmitPhysicalizedFrame(
                    *renderFrameResource, submittedToken.Unwrap());
                if (physicalizedSubmit.IsErr()) {
                    auto notifyDeviceLost = NotifySubmittedLifecycleDeviceLost(
                        lifecyclePath,
                        "RHI SubmitAndPresent failed after GPU submission, and physicalized "
                        "frame submit tracking also failed: " +
                            std::string(physicalizedSubmit.GetMessage()));
                    if (notifyDeviceLost.IsErr()) {
                        return Result<void>::Err(
                            notifyDeviceLost.GetError(),
                            "RHI SubmitAndPresent failed after GPU submission, then lifecycle "
                            "device-lost notification failed: " +
                                std::string(notifyDeviceLost.GetMessage()) +
                                "; physicalized submit tracking error: " +
                                std::string(physicalizedSubmit.GetMessage()) +
                                "; submit error: " + std::string(submitResult.GetMessage()));
                    }
                    return Result<void>::Err(
                        physicalizedSubmit.GetError(),
                        "RHI SubmitAndPresent failed after GPU submission, then physicalized "
                        "frame submit tracking failed: " +
                            std::string(physicalizedSubmit.GetMessage()) +
                            "; submit error: " + std::string(submitResult.GetMessage()));
                }
            } else {
                auto completedToken =
                    IssueAlreadyCompletedToken(*impl.rhiDevice_, "physicalized_rhi_submit_failed");
                if (completedToken.IsErr()) {
                    auto notifyDeviceLost = NotifySubmittedLifecycleDeviceLost(
                        lifecyclePath,
                        "RHI SubmitAndPresent failed before physicalized frame ownership could "
                        "be closed, and no completed abort token was available: " +
                            std::string(completedToken.GetMessage()));
                    if (notifyDeviceLost.IsErr()) {
                        return Result<void>::Err(
                            notifyDeviceLost.GetError(),
                            "RHI SubmitAndPresent failed before physicalized frame ownership "
                            "could be closed, and lifecycle device-lost notification failed: " +
                                std::string(notifyDeviceLost.GetMessage()) +
                                "; submit error: " + std::string(submitResult.GetMessage()));
                    }
                    return Result<void>::Err(
                        completedToken.GetError(),
                        "RHI SubmitAndPresent failed before physicalized frame ownership could be "
                        "closed, and no completed abort token was available: " +
                            std::string(completedToken.GetMessage()) +
                            "; submit error: " + std::string(submitResult.GetMessage()));
                }
                auto physicalizedAbort = physicalizationPath->AbortPhysicalizedFrame(
                    *renderFrameResource, completedToken.Unwrap(),
                    PhysicalizedFrameAbortReason::RhiSubmitFailedBeforeSubmission);
                if (physicalizedAbort.IsErr()) {
                    auto notifyDeviceLost = NotifySubmittedLifecycleDeviceLost(
                        lifecyclePath,
                        "RHI SubmitAndPresent failed before GPU submission, then physicalized "
                        "frame abort failed: " +
                            std::string(physicalizedAbort.GetMessage()));
                    if (notifyDeviceLost.IsErr()) {
                        return Result<void>::Err(
                            notifyDeviceLost.GetError(),
                            "RHI SubmitAndPresent failed before GPU submission, physicalized "
                            "frame abort failed, then lifecycle device-lost notification failed: " +
                                std::string(notifyDeviceLost.GetMessage()) +
                                "; physicalized abort error: " +
                                std::string(physicalizedAbort.GetMessage()) +
                                "; submit error: " + std::string(submitResult.GetMessage()));
                    }
                    return Result<void>::Err(
                        physicalizedAbort.GetError(),
                        "RHI SubmitAndPresent failed, then physicalized frame abort failed: " +
                            std::string(physicalizedAbort.GetMessage()) +
                            "; submit error: " + std::string(submitResult.GetMessage()));
                }
            }
        }
        if (submittedToken.IsOk()) {
            auto notifyDeviceLost = NotifySubmittedLifecycleDeviceLost(
                lifecyclePath, "RHI SubmitAndPresent failed after GPU submission: " +
                                   std::string(submitResult.GetMessage()));
            if (notifyDeviceLost.IsErr()) {
                return Result<void>::Err(
                    notifyDeviceLost.GetError(),
                    "RHI SubmitAndPresent failed after GPU submission, then lifecycle "
                    "device-lost notification failed: " +
                        std::string(notifyDeviceLost.GetMessage()) +
                        "; submit error: " + std::string(submitResult.GetMessage()));
            }
        } else {
            auto closeSubmitted = AbortSubmittedLifecycleWithoutGpuWork(
                lifecyclePath, render::RenderFrameAbortReason::DeviceLost);
            if (closeSubmitted.IsErr()) {
                return Result<void>::Err(
                    closeSubmitted.GetError(),
                    "RHI SubmitAndPresent failed before GPU submission, then submitted "
                    "lifecycle cleanup failed: " +
                        std::string(closeSubmitted.GetMessage()) +
                        "; submit error: " + std::string(submitResult.GetMessage()));
            }
        }
        return Result<void>::Err(submitResult.GetError(),
                                 "RHI SubmitAndPresent failed: " +
                                     std::string(submitResult.GetMessage()));
    }

    std::optional<Result<void>> physicalizedSubmitResult;
    if (physicalizedThisFrame && renderFrameResource.has_value()) {
        auto retirementToken =
            BuildSubmittedFrameToken(*impl.rhiDevice_, *renderFrameResource, progressBeforeSubmit);
        if (retirementToken.IsErr()) {
            physicalizedSubmitResult = Result<void>::Err(
                retirementToken.GetError(),
                "Physicalized frame submitted but retirement token creation failed: " +
                    std::string(retirementToken.GetMessage()));
        } else {
            physicalizedSubmitResult = physicalizationPath->SubmitPhysicalizedFrame(
                *renderFrameResource, retirementToken.Unwrap());
        }
    }
    if (physicalizedSubmitResult.has_value() && physicalizedSubmitResult->IsErr()) {
        const auto trackingMessage = std::string(physicalizedSubmitResult->GetMessage());
        auto notifyDeviceLost = NotifySubmittedLifecycleDeviceLost(
            lifecyclePath,
            "Physicalized frame submit tracking failed after successful RHI submission: " +
                trackingMessage);
        if (notifyDeviceLost.IsErr()) {
            return Result<void>::Err(
                notifyDeviceLost.GetError(),
                "Physicalized frame submit tracking failed after successful RHI submission, then "
                "lifecycle device-lost notification failed: " +
                    std::string(notifyDeviceLost.GetMessage()) +
                    "; physicalized submit tracking error: " + trackingMessage);
        }
        return Result<void>::Err(
            physicalizedSubmitResult->GetError(),
            "Physicalized frame submit tracking failed after successful RHI submission: " +
                trackingMessage);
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
