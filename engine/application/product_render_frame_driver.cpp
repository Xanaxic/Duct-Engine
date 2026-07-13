#include "product_render_frame_driver.h"

#include "engine/application/internal/application_internal.h"
#include "engine/application/product_render_frame_driver_detail.h"

#include "engine/core/error/error_code.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <optional>
#include <string>
#include <utility>

namespace duct::app::product_render_runtime {

namespace {

[[nodiscard]] auto AbortLifecycle(IRenderFrameLifecyclePath* lifecyclePath,
                                  render::RenderFrameAbortReason reason) -> Result<void> {
    if (lifecyclePath == nullptr) {
        return Result<void>::Ok();
    }
    return lifecyclePath->AbortRenderFrame(reason);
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

[[nodiscard]] auto BuildSubmittedFrameToken(RenderFrameResourceContext frameResource,
                                            rhi::GpuProgressValue submittedProgress)
    -> Result<rhi::GpuRetirementToken> {
    if (!submittedProgress.IsValid()) {
        return Result<rhi::GpuRetirementToken>::Err(
            ErrorCode::InvalidData,
            "RHI submitted outcome did not carry valid GPU progress for the physicalized frame",
            duct::ErrorSubsystem::Application);
    }
    return Result<rhi::GpuRetirementToken>::Ok(rhi::GpuRetirementToken{
        .queue = rhi::GpuQueueClass::Graphics,
        .progress = submittedProgress,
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

[[nodiscard]] auto CompleteEarlyRenderFrameAbort(Error root,
                                                 IRenderFrameLifecyclePath* lifecyclePath,
                                                 render::RenderFrameAbortReason lifecycleReason,
                                                 Result<void> physicalizedAbort,
                                                 std::string_view physicalizedAbortContext)
    -> Result<void> {
    if (physicalizedAbort.IsErr()) {
        root = std::move(root).WithRelated(std::move(physicalizedAbort)
                                               .TakeError()
                                               .WithContext(std::string(physicalizedAbortContext)));
    }

    auto lifecycleAbort = AbortLifecycle(lifecyclePath, lifecycleReason);
    if (lifecycleAbort.IsErr()) {
        root = std::move(root).WithRelated(
            std::move(lifecycleAbort)
                .TakeError()
                .WithContext("Render lifecycle abort during early render cleanup failed"));
    }
    return Result<void>::Err(std::move(root));
}

[[nodiscard]] auto CompleteEarlyRenderFrameAbort(Error root,
                                                 IRenderFrameLifecyclePath* lifecyclePath,
                                                 render::RenderFrameAbortReason lifecycleReason)
    -> Result<void> {
    return CompleteEarlyRenderFrameAbort(std::move(root), lifecyclePath, lifecycleReason,
                                         Result<void>::Ok(), {});
}

[[nodiscard]] auto AbortPreparedLifecycleWithoutGpuWork(IRenderFrameLifecyclePath* lifecyclePath,
                                                        render::RenderFrameAbortReason reason)
    -> Result<void> {
    if (lifecyclePath == nullptr) {
        return Result<void>::Ok();
    }
    return lifecyclePath->AbortPreparedRenderFrameWithoutGpuWork(reason);
}

[[nodiscard]] auto NotifySubmittedLifecycleDeviceLost(IRenderFrameLifecyclePath* lifecyclePath,
                                                      std::string message) -> Result<void> {
    if (lifecyclePath == nullptr) {
        return Result<void>::Ok();
    }
    return lifecyclePath->NotifySubmittedRenderFrameDeviceLost(message);
}

} // namespace

auto detail::RunProductRenderFrame(rhi::RHIDevice& rhiDevice, IRenderPath& renderPath,
                                   EngineContext& context) -> Result<void> {
    auto* lifecyclePath = dynamic_cast<IRenderFrameLifecyclePath*>(&renderPath);
    auto* physicalizationPath = dynamic_cast<IRenderFramePhysicalizationPath*>(&renderPath);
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

    auto tickResult = renderPath.Tick(context);
    if (tickResult.IsErr()) {
        auto error =
            std::move(tickResult)
                .TakeError()
                .WithContext("Render path '" + std::string(renderPath.Name()) + "' tick failed");
        return CompleteEarlyRenderFrameAbort(std::move(error), lifecyclePath,
                                             render::RenderFrameAbortReason::ValidationFailed);
    }

    if (physicalizationPath != nullptr) {
        auto rollbackToken = IssueAlreadyCompletedToken(rhiDevice, "physicalized_frame_rollback");
        if (rollbackToken.IsErr()) {
            auto error = std::move(rollbackToken)
                             .TakeError()
                             .WithContext("Physicalized frame rollback token creation failed "
                                          "before RHI BeginFrame");
            return CompleteEarlyRenderFrameAbort(std::move(error), lifecyclePath,
                                                 render::RenderFrameAbortReason::ValidationFailed);
        }
        physicalizeRollbackToken = rollbackToken.Unwrap();
    }

    auto beginResult = rhiDevice.BeginFrame();
    if (beginResult.IsErr()) {
        auto error = std::move(beginResult).TakeError().WithContext("RHI BeginFrame failed");
        return CompleteEarlyRenderFrameAbort(std::move(error), lifecyclePath,
                                             render::RenderFrameAbortReason::DeviceLost);
    }

    auto rhiFrameContext = rhiDevice.GetFrameResourceContext();
    if (rhiFrameContext.IsErr()) {
        const auto abortReason = rhiFrameContext.GetError().Code() == ErrorCode::DeviceLost
                                     ? render::RenderFrameAbortReason::DeviceLost
                                     : render::RenderFrameAbortReason::ValidationFailed;
        rhiDevice.AbortFrame();
        auto error = std::move(rhiFrameContext)
                         .TakeError()
                         .WithContext("RHI frame resource context query failed");
        return CompleteEarlyRenderFrameAbort(std::move(error), lifecyclePath, abortReason);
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
            rhiDevice.AbortFrame();
            auto error = std::move(bindFrameResource)
                             .TakeError()
                             .WithContext("Render lifecycle frame resource binding failed");
            return CompleteEarlyRenderFrameAbort(std::move(error), lifecyclePath,
                                                 render::RenderFrameAbortReason::ValidationFailed);
        }

        auto acquireResult = lifecyclePath->AcquireFrameOutputs(context);
        if (acquireResult.IsErr()) {
            rhiDevice.AbortFrame();
            auto error = std::move(acquireResult)
                             .TakeError()
                             .WithContext("Render lifecycle AcquireOutputs failed");
            return CompleteEarlyRenderFrameAbort(std::move(error), lifecyclePath,
                                                 render::RenderFrameAbortReason::ValidationFailed);
        }
    }

    auto cmdListResult = rhiDevice.BeginCommandList();
    if (cmdListResult.IsErr()) {
        rhiDevice.AbortFrame();
        auto error =
            std::move(cmdListResult).TakeError().WithContext("RHI BeginCommandList failed");
        return CompleteEarlyRenderFrameAbort(std::move(error), lifecyclePath,
                                             render::RenderFrameAbortReason::ValidationFailed);
    }
    auto* cmdList = cmdListResult.Unwrap();

    auto recBegin = cmdList->Begin();
    if (recBegin.IsErr()) {
        rhiDevice.AbortFrame();
        auto error = std::move(recBegin).TakeError().WithContext("CommandList::Begin failed");
        return CompleteEarlyRenderFrameAbort(std::move(error), lifecyclePath,
                                             render::RenderFrameAbortReason::ValidationFailed);
    }

    frame_graph::FrameGraph graph;
    if (lifecyclePath != nullptr) {
        auto graphBegin = lifecyclePath->BeginFrameGraphBuild(context);
        if (graphBegin.IsErr()) {
            rhiDevice.AbortFrame();
            auto error = std::move(graphBegin)
                             .TakeError()
                             .WithContext("Render lifecycle BeginGraphBuild failed");
            return CompleteEarlyRenderFrameAbort(std::move(error), lifecyclePath,
                                                 render::RenderFrameAbortReason::ValidationFailed);
        }
    }
    RenderPathFrameContext frameContext{
        .engine = context,
        .frameGraph = graph,
        .renderFrameResource = renderFrameResource,
    };
    auto graphBuildResult = renderPath.BuildFrameGraph(frameContext);
    if (graphBuildResult.IsErr()) {
        rhiDevice.AbortFrame();
        auto error = std::move(graphBuildResult)
                         .TakeError()
                         .WithContext("Render path '" + std::string(renderPath.Name()) +
                                      "' graph build failed");
        return CompleteEarlyRenderFrameAbort(std::move(error), lifecyclePath,
                                             render::RenderFrameAbortReason::ValidationFailed);
    }

    auto compileResult = graph.Compile();
    if (compileResult.IsErr()) {
        rhiDevice.AbortFrame();
        auto error = std::move(compileResult).TakeError().WithContext("FrameGraph::Compile failed");
        return CompleteEarlyRenderFrameAbort(std::move(error), lifecyclePath,
                                             render::RenderFrameAbortReason::ValidationFailed);
    }

    frame_graph::FrameGraphPhysicalization physicalization;
    bool physicalizedThisFrame = false;
    if (physicalizationPath != nullptr && renderFrameResource.has_value()) {
        if (!physicalizeRollbackToken.has_value()) {
            rhiDevice.AbortFrame();
            auto error =
                Error{ErrorCode::InvalidData,
                      "Physicalized frame rollback token was not created before RHI BeginFrame",
                      duct::ErrorSubsystem::Application};
            return CompleteEarlyRenderFrameAbort(std::move(error), lifecyclePath,
                                                 render::RenderFrameAbortReason::ValidationFailed);
        }
        auto physicalizeResult = physicalizationPath->PhysicalizeFrameGraph(
            graph, *renderFrameResource, *physicalizeRollbackToken);
        if (physicalizeResult.IsErr()) {
            rhiDevice.AbortFrame();
            auto error = std::move(physicalizeResult)
                             .TakeError()
                             .WithContext("FrameGraph physicalization failed");
            return CompleteEarlyRenderFrameAbort(std::move(error), lifecyclePath,
                                                 render::RenderFrameAbortReason::ValidationFailed);
        }
        physicalization = std::move(physicalizeResult).Unwrap();
        physicalizedThisFrame = HasPhysicalizedTransientResources(physicalization);
    }

    auto executeResult = graph.Execute(rhiDevice, *cmdList, physicalization);
    if (executeResult.IsErr()) {
        rhiDevice.AbortFrame();
        auto physicalizedAbort = AbortPhysicalizedNeverSubmitted(
            physicalizationPath, rhiDevice, renderFrameResource, physicalizedThisFrame,
            PhysicalizedFrameAbortReason::ExecuteFailed, "physicalized_execute_failed");
        auto error = std::move(executeResult).TakeError().WithContext("FrameGraph::Execute failed");
        return CompleteEarlyRenderFrameAbort(
            std::move(error), lifecyclePath, render::RenderFrameAbortReason::ValidationFailed,
            std::move(physicalizedAbort), "Physicalized frame abort after execute failure failed");
    }

    auto recEnd = cmdList->End();
    if (recEnd.IsErr()) {
        rhiDevice.AbortFrame();
        auto physicalizedAbort = AbortPhysicalizedNeverSubmitted(
            physicalizationPath, rhiDevice, renderFrameResource, physicalizedThisFrame,
            PhysicalizedFrameAbortReason::CommandRecordingFailed,
            "physicalized_command_end_failed");
        auto error = std::move(recEnd).TakeError().WithContext("CommandList::End failed");
        return CompleteEarlyRenderFrameAbort(
            std::move(error), lifecyclePath, render::RenderFrameAbortReason::ValidationFailed,
            std::move(physicalizedAbort),
            "Physicalized frame abort after command recording failure failed");
    }

    if (lifecyclePath != nullptr) {
        auto lifecyclePrepare = lifecyclePath->PrepareRenderFrameSubmission();
        if (lifecyclePrepare.IsErr()) {
            rhiDevice.AbortFrame();
            auto physicalizedAbort = AbortPhysicalizedNeverSubmitted(
                physicalizationPath, rhiDevice, renderFrameResource, physicalizedThisFrame,
                PhysicalizedFrameAbortReason::LifecycleSubmitFailed,
                "physicalized_lifecycle_submit_failed");
            auto error = std::move(lifecyclePrepare)
                             .TakeError()
                             .WithContext("Render lifecycle submission preparation failed");
            return CompleteEarlyRenderFrameAbort(
                std::move(error), lifecyclePath, render::RenderFrameAbortReason::ValidationFailed,
                std::move(physicalizedAbort),
                "Physicalized frame abort after lifecycle prepare failure failed");
        }
    }

    auto submitResult = rhiDevice.SubmitAndPresent(*cmdList);
    if (submitResult.IsErr()) {
        auto physicalizedAbort = AbortPhysicalizedNeverSubmitted(
            physicalizationPath, rhiDevice, renderFrameResource, physicalizedThisFrame,
            PhysicalizedFrameAbortReason::RhiSubmitFailedBeforeSubmission,
            "physicalized_rhi_submit_failed");
        auto lifecycleAbort = AbortPreparedLifecycleWithoutGpuWork(
            lifecyclePath, render::RenderFrameAbortReason::DeviceLost);
        auto error = std::move(submitResult)
                         .TakeError()
                         .WithContext("RHI SubmitAndPresent failed before GPU submission");
        if (physicalizedAbort.IsErr()) {
            error =
                std::move(error).WithRelated(std::move(physicalizedAbort)
                                                 .TakeError()
                                                 .WithContext("Physicalized frame abort failed"));
        }
        if (lifecycleAbort.IsErr()) {
            error =
                std::move(error).WithRelated(std::move(lifecycleAbort)
                                                 .TakeError()
                                                 .WithContext("Prepared lifecycle cleanup failed"));
        }
        return Result<void>::Err(std::move(error));
    }

    auto submitOutcome = std::move(submitResult).Unwrap();
    if (auto* untrackable = std::get_if<rhi::RhiUntrackableSubmission>(&submitOutcome)) {
        auto error = std::move(*untrackable)
                         .TakeError()
                         .WithContext("RHI submission became untrackable after GPU execution");
        if (lifecyclePath != nullptr) {
            auto confirm = lifecyclePath->ConfirmRenderFrameGpuSubmission();
            if (confirm.IsErr()) {
                error = std::move(error).WithRelated(std::move(confirm).TakeError().WithContext(
                    "Render lifecycle GPU submission confirmation failed"));
            }
            auto notifyDeviceLost = NotifySubmittedLifecycleDeviceLost(
                lifecyclePath, "GPU submission cannot be tracked safely");
            if (notifyDeviceLost.IsErr()) {
                error = std::move(error).WithRelated(
                    std::move(notifyDeviceLost)
                        .TakeError()
                        .WithContext("Lifecycle device-lost notification failed"));
            }
        }
        return Result<void>::Err(std::move(error));
    }

    rhi::GpuProgressValue submittedProgress{};
    if (auto* presented = std::get_if<rhi::RhiPresentedSubmission>(&submitOutcome)) {
        submittedProgress = presented->Progress();
    } else if (auto* outOfDate =
                   std::get_if<rhi::RhiSwapchainOutOfDateSubmission>(&submitOutcome)) {
        submittedProgress = outOfDate->Progress();
    } else if (auto* presentFailed = std::get_if<rhi::RhiPresentFailedSubmission>(&submitOutcome)) {
        submittedProgress = presentFailed->Progress();
    }

    if (lifecyclePath != nullptr) {
        auto confirm = lifecyclePath->ConfirmRenderFrameGpuSubmission();
        if (confirm.IsErr()) {
            auto error = std::move(confirm).TakeError().WithContext(
                "Render lifecycle GPU submission confirmation failed");
            if (auto* presentFailed =
                    std::get_if<rhi::RhiPresentFailedSubmission>(&submitOutcome)) {
                error = std::move(error).WithRelated(
                    std::move(*presentFailed)
                        .TakeError()
                        .WithContext("RHI present also failed after GPU submission"));
            }
            auto notifyDeviceLost = NotifySubmittedLifecycleDeviceLost(
                lifecyclePath, "RHI reported submission but lifecycle confirmation failed");
            if (notifyDeviceLost.IsErr()) {
                error = std::move(error).WithRelated(
                    std::move(notifyDeviceLost)
                        .TakeError()
                        .WithContext("Lifecycle device-lost notification failed"));
            }
            return Result<void>::Err(std::move(error));
        }
    }

    std::optional<Error> physicalizedSubmitError;
    if (physicalizedThisFrame && renderFrameResource.has_value()) {
        auto retirementToken = BuildSubmittedFrameToken(*renderFrameResource, submittedProgress);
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

    const bool wasPresented = std::holds_alternative<rhi::RhiPresentedSubmission>(submitOutcome);
    if (lifecyclePath != nullptr && wasPresented) {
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
    }

    std::optional<Error> presentFailure;
    if (auto* failed = std::get_if<rhi::RhiPresentFailedSubmission>(&submitOutcome)) {
        presentFailure =
            std::move(*failed).TakeError().WithContext("RHI present failed after GPU submission");
    }

    if (lifecyclePath != nullptr) {
        auto retireResult = lifecyclePath->RetireRenderFrame();
        if (retireResult.IsErr()) {
            auto retireError = std::move(retireResult)
                                   .TakeError()
                                   .WithContext("Render lifecycle RetireFrame failed");
            if (presentFailure.has_value()) {
                auto error = std::move(*presentFailure);
                error = std::move(error).WithRelated(std::move(retireError));
                return Result<void>::Err(std::move(error));
            }
            return Result<void>::Err(std::move(retireError));
        }
    }

    if (presentFailure.has_value()) {
        auto error = std::move(*presentFailure);
        if (error.Code() == ErrorCode::DeviceLost && lifecyclePath != nullptr) {
            auto notifyDeviceLost = NotifySubmittedLifecycleDeviceLost(
                lifecyclePath, "RHI present reported device loss after GPU submission");
            if (notifyDeviceLost.IsErr()) {
                error = std::move(error).WithRelated(
                    std::move(notifyDeviceLost)
                        .TakeError()
                        .WithContext("Lifecycle device-lost notification failed"));
            }
        }
        return Result<void>::Err(std::move(error));
    }

    return Result<void>::Ok();
}

auto RenderOneFrame(Application& app) -> Result<void> {
    auto& impl = *app.impl_;
    if (!impl.rhiDevice_) {
        return Result<void>::Ok();
    }
    if (!impl.renderPath_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Product render frame requires an explicit render path",
                                 duct::ErrorSubsystem::Application);
    }
    auto context = impl.BuildEngineContext();
    return detail::RunProductRenderFrame(*impl.rhiDevice_, *impl.renderPath_, context);
}

} // namespace duct::app::product_render_runtime
