#include "product_render_frame_driver.h"

#include "engine/application/internal/application_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <optional>
#include <string>
#include <utility>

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
                      std::string(abortResult.GetError().Message()).c_str());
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
        return Result<void>::Err(std::move(token).TakeError().WithContext(
            "Physicalized frame abort token creation failed"));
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
            return Result<void>::Err(std::move(lifecycleBegin)
                                         .TakeError()
                                         .WithContext("Render lifecycle BeginFrame failed"));
        }
    }

    auto tickResult = impl.renderPath_->Tick(context);
    if (tickResult.IsErr()) {
        AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
        return Result<void>::Err(std::move(tickResult)
                                     .TakeError()
                                     .WithContext("Render path '" +
                                                  std::string(impl.renderPath_->Name()) +
                                                  "' tick failed"));
    }

    if (physicalizationPath != nullptr) {
        auto rollbackToken =
            IssueAlreadyCompletedToken(*impl.rhiDevice_, "physicalized_frame_rollback");
        if (rollbackToken.IsErr()) {
            AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
            return Result<void>::Err(
                std::move(rollbackToken)
                    .TakeError()
                    .WithContext(
                        "Physicalized frame rollback token creation failed before RHI BeginFrame"));
        }
        physicalizeRollbackToken = rollbackToken.Unwrap();
    }

    auto beginResult = impl.rhiDevice_->BeginFrame();
    if (beginResult.IsErr()) {
        AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::DeviceLost);
        return Result<void>::Err(
            std::move(beginResult).TakeError().WithContext("RHI BeginFrame failed"));
    }

    auto rhiFrameContext = impl.rhiDevice_->GetFrameResourceContext();
    if (rhiFrameContext.IsErr()) {
        impl.rhiDevice_->AbortFrame();
        AbortLifecycle(lifecyclePath, rhiFrameContext.GetError().Code() == ErrorCode::DeviceLost
                                          ? render::RenderFrameAbortReason::DeviceLost
                                          : render::RenderFrameAbortReason::ValidationFailed);
        return Result<void>::Err(std::move(rhiFrameContext)
                                     .TakeError()
                                     .WithContext("RHI frame resource context query failed"));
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
            return Result<void>::Err(
                std::move(bindFrameResource)
                    .TakeError()
                    .WithContext("Render lifecycle frame resource binding failed"));
        }

        auto acquireResult = lifecyclePath->AcquireFrameOutputs(context);
        if (acquireResult.IsErr()) {
            impl.rhiDevice_->AbortFrame();
            AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
            return Result<void>::Err(std::move(acquireResult)
                                         .TakeError()
                                         .WithContext("Render lifecycle AcquireOutputs failed"));
        }
    }

    auto cmdListResult = impl.rhiDevice_->BeginCommandList();
    if (cmdListResult.IsErr()) {
        impl.rhiDevice_->AbortFrame();
        AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
        return Result<void>::Err(
            std::move(cmdListResult).TakeError().WithContext("RHI BeginCommandList failed"));
    }
    auto* cmdList = cmdListResult.Unwrap();

    auto recBegin = cmdList->Begin();
    if (recBegin.IsErr()) {
        impl.rhiDevice_->AbortFrame();
        AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
        return Result<void>::Err(
            std::move(recBegin).TakeError().WithContext("CommandList::Begin failed"));
    }

    frame_graph::FrameGraph graph;
    if (lifecyclePath != nullptr) {
        auto graphBegin = lifecyclePath->BeginFrameGraphBuild(context);
        if (graphBegin.IsErr()) {
            impl.rhiDevice_->AbortFrame();
            AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
            return Result<void>::Err(std::move(graphBegin)
                                         .TakeError()
                                         .WithContext("Render lifecycle BeginGraphBuild failed"));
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
        return Result<void>::Err(std::move(graphBuildResult)
                                     .TakeError()
                                     .WithContext("Render path '" +
                                                  std::string(impl.renderPath_->Name()) +
                                                  "' graph build failed"));
    }

    auto compileResult = graph.Compile();
    if (compileResult.IsErr()) {
        impl.rhiDevice_->AbortFrame();
        AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
        return Result<void>::Err(
            std::move(compileResult).TakeError().WithContext("FrameGraph::Compile failed"));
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
            return Result<void>::Err(std::move(physicalizeResult)
                                         .TakeError()
                                         .WithContext("FrameGraph physicalization failed"));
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
            auto error =
                std::move(executeResult).TakeError().WithContext("FrameGraph::Execute failed");
            error = std::move(error).WithRelated(
                std::move(physicalizedAbort)
                    .TakeError()
                    .WithContext("Physicalized frame abort after execute failure failed"));
            return Result<void>::Err(std::move(error));
        }
        AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
        return Result<void>::Err(
            std::move(executeResult).TakeError().WithContext("FrameGraph::Execute failed"));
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
            auto error = std::move(recEnd).TakeError().WithContext("CommandList::End failed");
            error = std::move(error).WithRelated(
                std::move(physicalizedAbort)
                    .TakeError()
                    .WithContext(
                        "Physicalized frame abort after command recording failure failed"));
            return Result<void>::Err(std::move(error));
        }
        AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
        return Result<void>::Err(
            std::move(recEnd).TakeError().WithContext("CommandList::End failed"));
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
                auto error = std::move(lifecycleSubmit)
                                 .TakeError()
                                 .WithContext("Render lifecycle Submit failed");
                error = std::move(error).WithRelated(
                    std::move(physicalizedAbort)
                        .TakeError()
                        .WithContext(
                            "Physicalized frame abort after lifecycle submit failure failed"));
                return Result<void>::Err(std::move(error));
            }
            AbortLifecycle(lifecyclePath, render::RenderFrameAbortReason::ValidationFailed);
            return Result<void>::Err(std::move(lifecycleSubmit)
                                         .TakeError()
                                         .WithContext("Render lifecycle Submit failed"));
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
                            std::string(physicalizedSubmit.GetError().Message()));
                    if (notifyDeviceLost.IsErr()) {
                        auto error =
                            std::move(submitResult)
                                .TakeError()
                                .WithContext("RHI SubmitAndPresent failed after GPU submission");
                        error = std::move(error).WithRelated(
                            std::move(physicalizedSubmit)
                                .TakeError()
                                .WithContext("Physicalized frame submit tracking failed"));
                        error = std::move(error).WithRelated(
                            std::move(notifyDeviceLost)
                                .TakeError()
                                .WithContext("Lifecycle device-lost notification failed"));
                        return Result<void>::Err(std::move(error));
                    }
                    auto error =
                        std::move(submitResult)
                            .TakeError()
                            .WithContext("RHI SubmitAndPresent failed after GPU submission");
                    error = std::move(error).WithRelated(
                        std::move(physicalizedSubmit)
                            .TakeError()
                            .WithContext("Physicalized frame submit tracking failed"));
                    return Result<void>::Err(std::move(error));
                }
            } else {
                auto completedToken =
                    IssueAlreadyCompletedToken(*impl.rhiDevice_, "physicalized_rhi_submit_failed");
                if (completedToken.IsErr()) {
                    auto notifyDeviceLost = NotifySubmittedLifecycleDeviceLost(
                        lifecyclePath,
                        "RHI SubmitAndPresent failed before physicalized frame ownership could "
                        "be closed, and no completed abort token was available: " +
                            std::string(completedToken.GetError().Message()));
                    if (notifyDeviceLost.IsErr()) {
                        auto error =
                            std::move(submitResult)
                                .TakeError()
                                .WithContext("RHI SubmitAndPresent failed before physicalized "
                                             "frame ownership could be closed");
                        error = std::move(error).WithRelated(
                            std::move(completedToken)
                                .TakeError()
                                .WithContext("Completed abort token creation failed"));
                        error = std::move(error).WithRelated(
                            std::move(notifyDeviceLost)
                                .TakeError()
                                .WithContext("Lifecycle device-lost notification failed"));
                        return Result<void>::Err(std::move(error));
                    }
                    auto error = std::move(submitResult)
                                     .TakeError()
                                     .WithContext("RHI SubmitAndPresent failed before physicalized "
                                                  "frame ownership could be closed");
                    error = std::move(error).WithRelated(
                        std::move(completedToken)
                            .TakeError()
                            .WithContext("Completed abort token creation failed"));
                    return Result<void>::Err(std::move(error));
                }
                auto physicalizedAbort = physicalizationPath->AbortPhysicalizedFrame(
                    *renderFrameResource, completedToken.Unwrap(),
                    PhysicalizedFrameAbortReason::RhiSubmitFailedBeforeSubmission);
                if (physicalizedAbort.IsErr()) {
                    auto notifyDeviceLost = NotifySubmittedLifecycleDeviceLost(
                        lifecyclePath,
                        "RHI SubmitAndPresent failed before GPU submission, then physicalized "
                        "frame abort failed: " +
                            std::string(physicalizedAbort.GetError().Message()));
                    if (notifyDeviceLost.IsErr()) {
                        auto error =
                            std::move(submitResult)
                                .TakeError()
                                .WithContext("RHI SubmitAndPresent failed before GPU submission");
                        error = std::move(error).WithRelated(
                            std::move(physicalizedAbort)
                                .TakeError()
                                .WithContext("Physicalized frame abort failed"));
                        error = std::move(error).WithRelated(
                            std::move(notifyDeviceLost)
                                .TakeError()
                                .WithContext("Lifecycle device-lost notification failed"));
                        return Result<void>::Err(std::move(error));
                    }
                    auto error =
                        std::move(submitResult)
                            .TakeError()
                            .WithContext("RHI SubmitAndPresent failed before GPU submission");
                    error = std::move(error).WithRelated(
                        std::move(physicalizedAbort)
                            .TakeError()
                            .WithContext("Physicalized frame abort failed"));
                    return Result<void>::Err(std::move(error));
                }
            }
        }
        if (submittedToken.IsOk()) {
            auto notifyDeviceLost = NotifySubmittedLifecycleDeviceLost(
                lifecyclePath, "RHI SubmitAndPresent failed after GPU submission: " +
                                   std::string(submitResult.GetError().Message()));
            if (notifyDeviceLost.IsErr()) {
                auto error = std::move(submitResult)
                                 .TakeError()
                                 .WithContext("RHI SubmitAndPresent failed after GPU submission");
                error = std::move(error).WithRelated(
                    std::move(notifyDeviceLost)
                        .TakeError()
                        .WithContext("Lifecycle device-lost notification failed"));
                return Result<void>::Err(std::move(error));
            }
        } else {
            auto closeSubmitted = AbortSubmittedLifecycleWithoutGpuWork(
                lifecyclePath, render::RenderFrameAbortReason::DeviceLost);
            if (closeSubmitted.IsErr()) {
                auto error = std::move(submitResult)
                                 .TakeError()
                                 .WithContext("RHI SubmitAndPresent failed before GPU submission");
                error = std::move(error).WithRelated(
                    std::move(closeSubmitted)
                        .TakeError()
                        .WithContext("Submitted lifecycle cleanup failed"));
                return Result<void>::Err(std::move(error));
            }
        }
        return Result<void>::Err(
            std::move(submitResult).TakeError().WithContext("RHI SubmitAndPresent failed"));
    }

    std::optional<Error> physicalizedSubmitError;
    if (physicalizedThisFrame && renderFrameResource.has_value()) {
        auto retirementToken =
            BuildSubmittedFrameToken(*impl.rhiDevice_, *renderFrameResource, progressBeforeSubmit);
        if (retirementToken.IsErr()) {
            physicalizedSubmitError =
                std::move(retirementToken)
                    .TakeError()
                    .WithContext(
                        "Physicalized frame submitted but retirement token creation failed");
        } else {
            auto physicalizedSubmit = physicalizationPath->SubmitPhysicalizedFrame(
                *renderFrameResource, retirementToken.Unwrap());
            if (physicalizedSubmit.IsErr()) {
                physicalizedSubmitError =
                    std::move(physicalizedSubmit)
                        .TakeError()
                        .WithContext("Physicalized frame submit tracking failed after successful "
                                     "RHI submission");
            }
        }
    }
    if (physicalizedSubmitError.has_value()) {
        const auto trackingMessage = std::string(physicalizedSubmitError->Message());
        auto notifyDeviceLost = NotifySubmittedLifecycleDeviceLost(
            lifecyclePath,
            "Physicalized frame submit tracking failed after successful RHI submission: " +
                trackingMessage);
        if (notifyDeviceLost.IsErr()) {
            auto error = std::move(*physicalizedSubmitError);
            error = std::move(error).WithRelated(
                std::move(notifyDeviceLost)
                    .TakeError()
                    .WithContext("Lifecycle device-lost notification failed"));
            return Result<void>::Err(std::move(error));
        }
        return Result<void>::Err(std::move(*physicalizedSubmitError));
    }

    if (lifecyclePath != nullptr) {
        auto presentResult = lifecyclePath->PresentRenderFrame();
        if (presentResult.IsErr()) {
            auto error =
                std::move(presentResult).TakeError().WithContext("Render lifecycle Present failed");
            auto retireAfterPresentFailure = lifecyclePath->RetireRenderFrame();
            if (retireAfterPresentFailure.IsErr()) {
                error = std::move(error).WithRelated(
                    std::move(retireAfterPresentFailure)
                        .TakeError()
                        .WithContext("Render lifecycle cleanup after Present failure failed"));
            }
            return Result<void>::Err(std::move(error));
        }
        auto retireResult = lifecyclePath->RetireRenderFrame();
        if (retireResult.IsErr()) {
            return Result<void>::Err(std::move(retireResult)
                                         .TakeError()
                                         .WithContext("Render lifecycle RetireFrame failed"));
        }
    }

    return Result<void>::Ok();
}

} // namespace duct::app::product_render_runtime
