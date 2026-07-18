#include "engine/application/internal/render_frame_transaction.h"

#include "engine/application/engine_context.h"
#include "engine/application/render_path_runtime_contract.h"
#include "engine/core/error/assert.h"
#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

namespace duct::app::product_render_runtime::detail {

namespace {

constexpr log::Category kLogCategory{"RenderFrameTransaction"};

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
            ErrorSubsystem::Application);
    }
    return Result<rhi::GpuRetirementToken>::Ok(rhi::GpuRetirementToken{
        .queue = rhi::GpuQueueClass::Graphics,
        .progress = submittedProgress,
        .frameSerial = frameResource.frameSerial,
    });
}

} // namespace

struct RenderFrameTransaction::Impl {
    enum class Phase : std::uint8_t {
        Created,
        PathActive,
        RhiActive,
        GraphCompiled,
        ResourcesReady,
        SubmissionPrepared,
        SubmissionAttemptedNoGpuWork,
        SubmittedTrackable,
        SubmittedUntrackable,
        Retired,
        Aborted,
        DeviceLost,
    };

    enum class LifecycleAbortKind : std::uint8_t {
        None,
        Early,
        Prepared,
    };

    struct AbortPlan {
        bool abortRhiFrame = false;
        bool abortPhysicalizedResources = false;
        LifecycleAbortKind lifecycle = LifecycleAbortKind::None;
    };

    Impl(rhi::RHIDevice& deviceRef, RenderPathRuntimeContract& runtimeRef,
         EngineContext& contextRef)
        : device(deviceRef), runtime(runtimeRef), path(runtimeRef.Path()), context(contextRef) {
        std::visit(
            [&](auto& services) {
                using Services = std::remove_cvref_t<decltype(services)>;
                if constexpr (std::is_same_v<Services, ManagedImportedFrameServices>) {
                    lifecycle = &services.lifecycle.get();
                } else if constexpr (std::is_same_v<Services, ManagedPhysicalizedFrameServices>) {
                    lifecycle = &services.lifecycle.get();
                    physicalizationService = &services.physicalization.get();
                }
            },
            runtime.Services());
    }

    ~Impl() {
        if (IsTerminal()) {
            return;
        }
        DUCT_LOG_FATAL(kLogCategory, "Render frame transaction destroyed before terminal state");
        if (HasActiveRhiFrame()) {
            device.AbortFrame();
        }
        DUCT_ASSERT(false, "Render frame transaction must be explicitly terminalized");
    }

    [[nodiscard]] auto BeginPath() -> Result<void> {
        if (lifecycle != nullptr) {
            auto lifecycleBegin = lifecycle->BeginRenderFrame(context);
            if (lifecycleBegin.IsErr()) {
                phase = Phase::Aborted;
                return Result<void>::Err(std::move(lifecycleBegin)
                                             .TakeError()
                                             .WithContext("Render lifecycle BeginFrame failed"));
            }
        }
        phase = Phase::PathActive;
        return Result<void>::Ok();
    }

    [[nodiscard]] auto Run() -> Result<void> {
        if (phase != Phase::PathActive) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Render frame transaction Run requires PathActive phase",
                                     ErrorSubsystem::Application);
        }

        auto tickResult = path.Tick(context);
        if (tickResult.IsErr()) {
            auto error =
                std::move(tickResult)
                    .TakeError()
                    .WithContext("Render path '" + std::string(path.Name()) + "' tick failed");
            return AbortUnsubmitted(std::move(error),
                                    render::RenderFrameAbortReason::ValidationFailed);
        }

        if (physicalizationService != nullptr) {
            auto rollbackToken = IssueAlreadyCompletedToken(device, "physicalized_frame_rollback");
            if (rollbackToken.IsErr()) {
                auto error = std::move(rollbackToken)
                                 .TakeError()
                                 .WithContext("Physicalized frame rollback token creation failed "
                                              "before RHI BeginFrame");
                return AbortUnsubmitted(std::move(error),
                                        render::RenderFrameAbortReason::ValidationFailed);
            }
            physicalizeRollbackToken = rollbackToken.Unwrap();
        }

        auto beginResult = device.BeginFrame();
        if (beginResult.IsErr()) {
            auto error = std::move(beginResult).TakeError().WithContext("RHI BeginFrame failed");
            return AbortUnsubmitted(std::move(error), render::RenderFrameAbortReason::DeviceLost);
        }
        phase = Phase::RhiActive;

        auto rhiFrameContext = device.GetFrameResourceContext();
        if (rhiFrameContext.IsErr()) {
            const auto abortReason = rhiFrameContext.GetError().Code() == ErrorCode::DeviceLost
                                         ? render::RenderFrameAbortReason::DeviceLost
                                         : render::RenderFrameAbortReason::ValidationFailed;
            auto error = std::move(rhiFrameContext)
                             .TakeError()
                             .WithContext("RHI frame resource context query failed");
            return AbortUnsubmitted(std::move(error), abortReason);
        }
        const auto rhiFrame = rhiFrameContext.Unwrap();
        frameResource = RenderFrameResourceContext{
            .frameSlot = rhiFrame.frameSlot,
            .framesInFlight = rhiFrame.framesInFlight,
            .frameSerial = rhiFrame.frameSerial,
        };

        if (lifecycle != nullptr) {
            auto bindFrameResource = lifecycle->BindFrameResourceContext(*frameResource);
            if (bindFrameResource.IsErr()) {
                auto error = std::move(bindFrameResource)
                                 .TakeError()
                                 .WithContext("Render lifecycle frame resource binding failed");
                return AbortUnsubmitted(std::move(error),
                                        render::RenderFrameAbortReason::ValidationFailed);
            }
            auto acquireResult = lifecycle->AcquireFrameOutputs(context);
            if (acquireResult.IsErr()) {
                auto error = std::move(acquireResult)
                                 .TakeError()
                                 .WithContext("Render lifecycle AcquireOutputs failed");
                return AbortUnsubmitted(std::move(error),
                                        render::RenderFrameAbortReason::ValidationFailed);
            }
        }

        auto cmdListResult = device.BeginCommandList();
        if (cmdListResult.IsErr()) {
            auto error =
                std::move(cmdListResult).TakeError().WithContext("RHI BeginCommandList failed");
            return AbortUnsubmitted(std::move(error),
                                    render::RenderFrameAbortReason::ValidationFailed);
        }
        auto* cmdList = cmdListResult.Unwrap();

        auto recBegin = cmdList->Begin();
        if (recBegin.IsErr()) {
            auto error = std::move(recBegin).TakeError().WithContext("CommandList::Begin failed");
            return AbortUnsubmitted(std::move(error),
                                    render::RenderFrameAbortReason::ValidationFailed);
        }

        frame_graph::FrameGraph graph;
        if (lifecycle != nullptr) {
            auto graphBegin = lifecycle->BeginFrameGraphBuild(context);
            if (graphBegin.IsErr()) {
                auto error = std::move(graphBegin)
                                 .TakeError()
                                 .WithContext("Render lifecycle BeginGraphBuild failed");
                return AbortUnsubmitted(std::move(error),
                                        render::RenderFrameAbortReason::ValidationFailed);
            }
        }
        RenderPathFrameContext frameContext{
            .engine = context,
            .frameGraph = graph,
            .renderFrameResource = frameResource,
        };
        auto graphBuildResult = path.BuildFrameGraph(frameContext);
        if (graphBuildResult.IsErr()) {
            auto error = std::move(graphBuildResult)
                             .TakeError()
                             .WithContext("Render path '" + std::string(path.Name()) +
                                          "' graph build failed");
            return AbortUnsubmitted(std::move(error),
                                    render::RenderFrameAbortReason::ValidationFailed);
        }

        auto compileResult = graph.Compile();
        if (compileResult.IsErr()) {
            auto error =
                std::move(compileResult).TakeError().WithContext("FrameGraph::Compile failed");
            return AbortUnsubmitted(std::move(error),
                                    render::RenderFrameAbortReason::ValidationFailed);
        }
        phase = Phase::GraphCompiled;

        auto requiresPhysicalization = graph.RequiresTransientPhysicalization();
        if (requiresPhysicalization.IsErr()) {
            auto error = std::move(requiresPhysicalization)
                             .TakeError()
                             .WithContext("FrameGraph physicalization requirement query failed");
            return AbortUnsubmitted(std::move(error),
                                    render::RenderFrameAbortReason::ValidationFailed);
        }
        if (requiresPhysicalization.Unwrap() && physicalizationService == nullptr) {
            const auto message =
                std::holds_alternative<ManagedImportedFrameServices>(runtime.Services())
                    ? "Managed imported render path built a FrameGraph that requires "
                      "physicalization"
                    : "Lab/test render path built a FrameGraph that requires physicalization";
            auto error = Error{ErrorCode::InvalidData, message, ErrorSubsystem::Application};
            return AbortUnsubmitted(std::move(error),
                                    render::RenderFrameAbortReason::ValidationFailed);
        }

        if (physicalizationService != nullptr) {
            if (!physicalizeRollbackToken.has_value()) {
                auto error =
                    Error{ErrorCode::InvalidData,
                          "Physicalized frame rollback token was not created before RHI BeginFrame",
                          ErrorSubsystem::Application};
                return AbortUnsubmitted(std::move(error),
                                        render::RenderFrameAbortReason::ValidationFailed);
            }
            auto physicalizeResult = physicalizationService->PhysicalizeFrameGraph(
                graph, *frameResource, *physicalizeRollbackToken);
            if (physicalizeResult.IsErr()) {
                auto error = std::move(physicalizeResult)
                                 .TakeError()
                                 .WithContext("FrameGraph physicalization failed");
                return AbortUnsubmitted(std::move(error),
                                        render::RenderFrameAbortReason::ValidationFailed);
            }
            physicalization = std::move(physicalizeResult).Unwrap();
        }
        phase = Phase::ResourcesReady;

        auto executeResult = graph.Execute(device, *cmdList, physicalization);
        if (executeResult.IsErr()) {
            auto error =
                std::move(executeResult).TakeError().WithContext("FrameGraph::Execute failed");
            return AbortUnsubmitted(std::move(error),
                                    render::RenderFrameAbortReason::ValidationFailed,
                                    PhysicalizedFrameAbortReason::ExecuteFailed,
                                    "Physicalized frame abort after execute failure failed");
        }

        auto recEnd = cmdList->End();
        if (recEnd.IsErr()) {
            auto error = std::move(recEnd).TakeError().WithContext("CommandList::End failed");
            return AbortUnsubmitted(
                std::move(error), render::RenderFrameAbortReason::ValidationFailed,
                PhysicalizedFrameAbortReason::CommandRecordingFailed,
                "Physicalized frame abort after command recording failure failed");
        }

        if (lifecycle != nullptr) {
            auto lifecyclePrepare = lifecycle->PrepareRenderFrameSubmission();
            if (lifecyclePrepare.IsErr()) {
                auto error = std::move(lifecyclePrepare)
                                 .TakeError()
                                 .WithContext("Render lifecycle submission preparation failed");
                return AbortUnsubmitted(
                    std::move(error), render::RenderFrameAbortReason::ValidationFailed,
                    PhysicalizedFrameAbortReason::LifecycleSubmitFailed,
                    "Physicalized frame abort after lifecycle prepare failure failed");
            }
        }
        phase = Phase::SubmissionPrepared;

        auto submitResult = device.SubmitAndPresent(*cmdList);
        if (submitResult.IsErr()) {
            phase = Phase::SubmissionAttemptedNoGpuWork;
            auto error = std::move(submitResult)
                             .TakeError()
                             .WithContext("RHI SubmitAndPresent failed before GPU submission");
            return AbortUnsubmitted(std::move(error), render::RenderFrameAbortReason::DeviceLost,
                                    PhysicalizedFrameAbortReason::RhiSubmitFailedBeforeSubmission,
                                    "Physicalized frame abort failed");
        }

        auto submitOutcome = std::move(submitResult).Unwrap();
        if (auto* untrackable = std::get_if<rhi::RhiUntrackableSubmission>(&submitOutcome)) {
            phase = Phase::SubmittedUntrackable;
            auto error = std::move(*untrackable)
                             .TakeError()
                             .WithContext("RHI submission became untrackable after GPU execution");
            if (lifecycle != nullptr) {
                auto confirm = lifecycle->ConfirmRenderFrameGpuSubmission();
                if (confirm.IsErr()) {
                    error = std::move(error).WithRelated(std::move(confirm).TakeError().WithContext(
                        "Render lifecycle GPU submission confirmation failed"));
                }
                auto notify = lifecycle->NotifySubmittedRenderFrameDeviceLost(
                    "GPU submission cannot be tracked safely");
                if (notify.IsErr()) {
                    error = std::move(error).WithRelated(std::move(notify).TakeError().WithContext(
                        "Lifecycle device-lost notification failed"));
                }
            }
            phase = Phase::DeviceLost;
            return Result<void>::Err(std::move(error));
        }

        phase = Phase::SubmittedTrackable;
        rhi::GpuProgressValue submittedProgress{};
        if (auto* presented = std::get_if<rhi::RhiPresentedSubmission>(&submitOutcome)) {
            submittedProgress = presented->Progress();
        } else if (auto* outOfDate =
                       std::get_if<rhi::RhiSwapchainOutOfDateSubmission>(&submitOutcome)) {
            submittedProgress = outOfDate->Progress();
        } else if (auto* presentFailed =
                       std::get_if<rhi::RhiPresentFailedSubmission>(&submitOutcome)) {
            submittedProgress = presentFailed->Progress();
        }

        if (lifecycle != nullptr) {
            auto confirm = lifecycle->ConfirmRenderFrameGpuSubmission();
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
                auto notify = lifecycle->NotifySubmittedRenderFrameDeviceLost(
                    "RHI reported submission but lifecycle confirmation failed");
                if (notify.IsErr()) {
                    error = std::move(error).WithRelated(std::move(notify).TakeError().WithContext(
                        "Lifecycle device-lost notification failed"));
                }
                phase = Phase::DeviceLost;
                return Result<void>::Err(std::move(error));
            }
        }

        if (HasPhysicalizedTransientResources(physicalization)) {
            auto retirementToken = BuildSubmittedFrameToken(*frameResource, submittedProgress);
            if (retirementToken.IsErr()) {
                auto error =
                    std::move(retirementToken)
                        .TakeError()
                        .WithContext(
                            "Physicalized frame submitted but retirement token creation failed");
                return FailSubmittedTracking(std::move(error));
            }
            auto physicalizedSubmit = physicalizationService->SubmitPhysicalizedFrame(
                *frameResource, retirementToken.Unwrap());
            if (physicalizedSubmit.IsErr()) {
                auto error = std::move(physicalizedSubmit)
                                 .TakeError()
                                 .WithContext("Physicalized frame submit tracking failed after "
                                              "successful RHI submission");
                return FailSubmittedTracking(std::move(error));
            }
        }

        const bool wasPresented =
            std::holds_alternative<rhi::RhiPresentedSubmission>(submitOutcome);
        if (lifecycle != nullptr && wasPresented) {
            auto presentResult = lifecycle->PresentRenderFrame();
            if (presentResult.IsErr()) {
                auto error = std::move(presentResult)
                                 .TakeError()
                                 .WithContext("Render lifecycle Present failed");
                auto retire = lifecycle->RetireRenderFrame();
                if (retire.IsErr()) {
                    error = std::move(error).WithRelated(std::move(retire).TakeError().WithContext(
                        "Render lifecycle cleanup after Present failure failed"));
                    phase = Phase::DeviceLost;
                } else {
                    phase = Phase::Retired;
                }
                return Result<void>::Err(std::move(error));
            }
        }

        std::optional<Error> presentFailure;
        if (auto* failed = std::get_if<rhi::RhiPresentFailedSubmission>(&submitOutcome)) {
            presentFailure = std::move(*failed).TakeError().WithContext(
                "RHI present failed after GPU submission");
        }

        if (lifecycle != nullptr) {
            auto retireResult = lifecycle->RetireRenderFrame();
            if (retireResult.IsErr()) {
                auto retireError = std::move(retireResult)
                                       .TakeError()
                                       .WithContext("Render lifecycle RetireFrame failed");
                phase = Phase::DeviceLost;
                if (presentFailure.has_value()) {
                    auto error = std::move(*presentFailure);
                    error = std::move(error).WithRelated(std::move(retireError));
                    return Result<void>::Err(std::move(error));
                }
                return Result<void>::Err(std::move(retireError));
            }
        }
        phase = Phase::Retired;

        if (presentFailure.has_value()) {
            auto error = std::move(*presentFailure);
            if (error.Code() == ErrorCode::DeviceLost && lifecycle != nullptr) {
                auto notify = lifecycle->NotifySubmittedRenderFrameDeviceLost(
                    "RHI present reported device loss after GPU submission");
                if (notify.IsErr()) {
                    error = std::move(error).WithRelated(std::move(notify).TakeError().WithContext(
                        "Lifecycle device-lost notification failed"));
                }
                phase = Phase::DeviceLost;
            }
            return Result<void>::Err(std::move(error));
        }

        return Result<void>::Ok();
    }

    [[nodiscard]] auto
    AbortUnsubmitted(Error root, render::RenderFrameAbortReason lifecycleReason,
                     std::optional<PhysicalizedFrameAbortReason> physicalizedReason = std::nullopt,
                     std::string_view physicalizedAbortContext = {}) -> Result<void> {
        const auto abortPhase = phase;
        const auto abortPlan = ResolveAbortPlan(abortPhase);
        if (abortPlan.abortRhiFrame) {
            device.AbortFrame();
        }

        if (abortPlan.abortPhysicalizedResources && physicalizedReason.has_value() &&
            HasPhysicalizedTransientResources(physicalization)) {
            auto physicalizedAbort = AbortPhysicalized(*physicalizedReason);
            if (physicalizedAbort.IsErr()) {
                root = std::move(root).WithRelated(
                    std::move(physicalizedAbort)
                        .TakeError()
                        .WithContext(std::string(physicalizedAbortContext)));
            }
        }

        Result<void> lifecycleAbort = Result<void>::Ok();
        if (lifecycle != nullptr) {
            switch (abortPlan.lifecycle) {
            case LifecycleAbortKind::None:
                break;
            case LifecycleAbortKind::Early:
                lifecycleAbort = lifecycle->AbortRenderFrame(lifecycleReason);
                break;
            case LifecycleAbortKind::Prepared:
                lifecycleAbort = lifecycle->AbortPreparedRenderFrameWithoutGpuWork(lifecycleReason);
                break;
            }
        }
        if (lifecycleAbort.IsErr()) {
            const auto contextMessage =
                abortPlan.lifecycle == LifecycleAbortKind::Prepared
                    ? "Prepared lifecycle cleanup failed"
                    : "Render lifecycle abort during early render cleanup failed";
            root = std::move(root).WithRelated(
                std::move(lifecycleAbort).TakeError().WithContext(contextMessage));
        }
        phase = Phase::Aborted;
        return Result<void>::Err(std::move(root));
    }

    [[nodiscard]] static auto ResolveAbortPlan(Phase abortPhase) noexcept -> AbortPlan {
        switch (abortPhase) {
        case Phase::Created:
            return {};
        case Phase::PathActive:
            return {.lifecycle = LifecycleAbortKind::Early};
        case Phase::RhiActive:
        case Phase::GraphCompiled:
            return {.abortRhiFrame = true, .lifecycle = LifecycleAbortKind::Early};
        case Phase::ResourcesReady:
            return {.abortRhiFrame = true,
                    .abortPhysicalizedResources = true,
                    .lifecycle = LifecycleAbortKind::Early};
        case Phase::SubmissionPrepared:
            return {.abortRhiFrame = true,
                    .abortPhysicalizedResources = true,
                    .lifecycle = LifecycleAbortKind::Prepared};
        case Phase::SubmissionAttemptedNoGpuWork:
            return {.abortPhysicalizedResources = true, .lifecycle = LifecycleAbortKind::Prepared};
        case Phase::SubmittedTrackable:
        case Phase::SubmittedUntrackable:
        case Phase::Retired:
        case Phase::Aborted:
        case Phase::DeviceLost:
            DUCT_ASSERT(false, "Submitted or terminal phases cannot use unsubmitted cleanup");
            return {};
        }
        DUCT_ASSERT(false, "Unknown render frame transaction phase");
        return {};
    }

    [[nodiscard]] auto AbortPhysicalized(PhysicalizedFrameAbortReason reason) -> Result<void> {
        if (physicalizationService == nullptr || !frameResource.has_value()) {
            return Result<void>::Ok();
        }
        auto token = IssueAlreadyCompletedToken(device, "physicalized_frame_abort");
        if (token.IsErr()) {
            return Result<void>::Err(std::move(token).TakeError().WithContext(
                "Physicalized frame abort token creation failed"));
        }
        return physicalizationService->AbortPhysicalizedFrame(*frameResource, token.Unwrap(),
                                                              reason);
    }

    [[nodiscard]] auto FailSubmittedTracking(Error root) -> Result<void> {
        const auto trackingMessage = std::string(root.Message());
        if (lifecycle != nullptr) {
            auto notify = lifecycle->NotifySubmittedRenderFrameDeviceLost(
                "Physicalized frame submit tracking failed after successful RHI submission: " +
                trackingMessage);
            if (notify.IsErr()) {
                root = std::move(root).WithRelated(std::move(notify).TakeError().WithContext(
                    "Lifecycle device-lost notification failed"));
            }
        }
        phase = Phase::DeviceLost;
        return Result<void>::Err(std::move(root));
    }

    [[nodiscard]] auto HasActiveRhiFrame() const noexcept -> bool {
        return phase == Phase::RhiActive || phase == Phase::GraphCompiled ||
               phase == Phase::ResourcesReady || phase == Phase::SubmissionPrepared;
    }

    [[nodiscard]] auto IsTerminal() const noexcept -> bool {
        return phase == Phase::Retired || phase == Phase::Aborted || phase == Phase::DeviceLost;
    }

    rhi::RHIDevice& device;
    RenderPathRuntimeContract& runtime;
    IRenderPath& path;
    EngineContext& context;
    IRenderFrameLifecyclePath* lifecycle = nullptr;
    IRenderFramePhysicalizationPath* physicalizationService = nullptr;
    Phase phase = Phase::Created;
    std::optional<RenderFrameResourceContext> frameResource;
    std::optional<rhi::GpuRetirementToken> physicalizeRollbackToken;
    frame_graph::FrameGraphPhysicalization physicalization;
};

auto RenderFrameTransaction::Begin(rhi::RHIDevice& device,
                                   RenderPathRuntimeContract& renderPathRuntime,
                                   EngineContext& context) -> Result<RenderFrameTransaction> {
    auto impl = std::make_unique<Impl>(device, renderPathRuntime, context);
    auto begin = impl->BeginPath();
    if (begin.IsErr()) {
        return Result<RenderFrameTransaction>::Err(std::move(begin).TakeError());
    }
    return Result<RenderFrameTransaction>::Ok(RenderFrameTransaction(std::move(impl)));
}

RenderFrameTransaction::RenderFrameTransaction(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl)) {}

RenderFrameTransaction::~RenderFrameTransaction() = default;
RenderFrameTransaction::RenderFrameTransaction(RenderFrameTransaction&&) noexcept = default;
auto RenderFrameTransaction::operator=(RenderFrameTransaction&&) noexcept
    -> RenderFrameTransaction& = default;

auto RenderFrameTransaction::Run() -> Result<void> {
    if (impl_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Cannot run a moved-from render frame transaction",
                                 ErrorSubsystem::Application);
    }
    return impl_->Run();
}

} // namespace duct::app::product_render_runtime::detail
