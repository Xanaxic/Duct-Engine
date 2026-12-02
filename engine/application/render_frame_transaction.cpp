#include "engine/application/internal/render_frame_transaction.h"

#include "engine/application/engine_context.h"
#include "engine/application/frame_timing.h"
#include "engine/application/gpu_frame_timer.h"
#include "engine/application/render_path_runtime_contract.h"
#include "engine/application/supplemental_presentation_path.h"
#include "engine/core/error/assert.h"
#include "engine/core/error/error.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/core/profiler/profiler.h"
#include "engine/platform/timer.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace duct::app::product_render_runtime::detail {

namespace {

constexpr log::Category kLogCategory{"RenderFrameTransaction"};

[[nodiscard]] auto AcquireRollbackProof(rhi::Device& device) -> Result<rhi::GpuRetirementToken> {
    // The graph may roll back never-submitted allocations or recycle already-retired slots.
    // Neither operation has a dependency on unrelated, still-executing work on another lane.
    DUCT_TRY_ASSIGN(const auto completed, device.PollCompletedFrontier());
    if (!completed.IsEmpty())
        return Result<rhi::GpuRetirementToken>::Ok({.frontier = completed});

    // Establish the first nonzero proof on a fresh device.
    return device.IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics,
                                                "physicalized_frame_rollback");
}

[[nodiscard]] auto BuildSubmittedFrameToken(const rhi::Device& device,
                                            FrameResourceContext frameResource,
                                            rhi::GpuProgressValue submittedProgress)
    -> Result<rhi::GpuRetirementToken> {
    if (!submittedProgress.IsValid()) {
        return Result<rhi::GpuRetirementToken>::Err(
            ErrorCode::InvalidData,
            "RHI submitted batch did not carry valid GPU progress for the physicalized frame",
            ErrorSubsystem::Application);
    }
    return Result<rhi::GpuRetirementToken>::Ok(
        device.GraphicsRetirementToken(submittedProgress, frameResource.frameSerial));
}

[[nodiscard]] auto MapNotPresentedReason(rhi::NotPresentedReason reason) noexcept
    -> FrameNotPresentedReason {
    switch (reason) {
    case rhi::NotPresentedReason::OutOfDate:
        return FrameNotPresentedReason::PresentationOutOfDateAfterSubmission;
    case rhi::NotPresentedReason::Occluded:
        return FrameNotPresentedReason::PresentationOccludedAfterSubmission;
    case rhi::NotPresentedReason::SurfaceLost:
        return FrameNotPresentedReason::PresentationSurfaceLost;
    case rhi::NotPresentedReason::StillDrawing:
        return FrameNotPresentedReason::PresentationStillDrawing;
    }
    DUCT_ASSERT(false, "Unknown RHI not-present reason");
    return FrameNotPresentedReason::PresentationSurfaceLost;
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
        bool abortRhiBatch = false;
        bool abortPhysicalizedResources = false;
        LifecycleAbortKind lifecycle = LifecycleAbortKind::None;
    };

    struct UnsubmittedCleanupOutcome {
        Error diagnostic;
        bool cleanupFailed = false;
    };

    Impl(rhi::Device& deviceRef, RenderPathRuntimeContract& runtimeRef, EngineContext& contextRef,
         GpuFrameTimer* timerRef, FrameTiming* frameTimingRef)
        : device(deviceRef), runtime(runtimeRef), path(runtimeRef.Path()),
          supplemental(runtimeRef.SupplementalPresentation()), context(contextRef), timer(timerRef),
          frameTiming(frameTimingRef) {
        if (frameTiming) {
            frameTiming->frameSerial = 0;
            frameTiming->waits.emplace();
        }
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
        if (activeBatch.has_value()) {
            auto aborted = device.AbortPresentationBatch(std::move(*activeBatch));
            activeBatch.reset();
            if (aborted.IsErr()) {
                DUCT_LOG_ERROR(kLogCategory, "Emergency presentation-batch abort failed: %s",
                               std::string(aborted.GetError().Message()).c_str());
            }
        }
        DUCT_ASSERT(false, "Render frame transaction must be explicitly terminalized");
    }

    [[nodiscard]] auto CollectPresentationTargets() -> Result<void> {
        presentationRequests.clear();
        supplementalTargets.clear();
        presentationRequests.push_back(
            rhi::PresentationTargetRequest{.target = context.primaryPresentationTarget});
        if (supplemental == nullptr) {
            return Result<void>::Ok();
        }

        auto collected = supplemental->CollectPresentationTargets(context);
        if (collected.IsErr()) {
            return Result<void>::Err(std::move(collected).TakeError());
        }
        supplementalTargets = std::move(collected).Unwrap();
        for (std::size_t index = 0; index < supplementalTargets.size(); ++index) {
            const auto target = supplementalTargets[index];
            if (!target.IsValid()) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "Supplemental presentation owner returned an invalid target handle",
                    ErrorSubsystem::Application);
            }
            if (target == context.primaryPresentationTarget) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "Supplemental presentation owner attempted to collect the primary target",
                    ErrorSubsystem::Application);
            }
            for (std::size_t previous = 0; previous < index; ++previous) {
                if (supplementalTargets[previous] == target) {
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        "Supplemental presentation owner returned a duplicate target",
                        ErrorSubsystem::Application);
                }
            }

            auto infoResult = device.GetPresentationTargetInfo(target);
            if (infoResult.IsErr()) {
                return Result<void>::Err(
                    std::move(infoResult)
                        .TakeError()
                        .WithContext("Supplemental presentation target is not live"));
            }
            const auto info = infoResult.Unwrap();
            if (info.pacingRole != rhi::PresentationPacingRole::Follower) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "Supplemental presentation target must use the Follower pacing role",
                    ErrorSubsystem::Application);
            }
            if (!info.windowId.IsValid() || !supplemental->OwnsSupplementalWindow(info.windowId)) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "Supplemental presentation target WindowId is not owned by its path",
                    ErrorSubsystem::Application);
            }
            presentationRequests.push_back(rhi::PresentationTargetRequest{.target = target});
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] bool WasRequested(rhi::PresentationTargetHandle target) const noexcept {
        for (const auto& request : presentationRequests) {
            if (request.target == target) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] bool IsSupplementalTarget(rhi::PresentationTargetHandle target) const noexcept {
        for (const auto candidate : supplementalTargets) {
            if (candidate == target) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] auto
    ValidateTargetFactSet(std::span<const rhi::AcquiredPresentationTarget> acquired,
                          std::span<const rhi::UnavailablePresentationTarget> unavailable,
                          std::span<const rhi::FailedPresentationTargetAcquire> failed) const
        -> Result<void> {
        if (acquired.size() + unavailable.size() + failed.size() != presentationRequests.size()) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Presentation batch fact count does not match the requested target count",
                ErrorSubsystem::Application);
        }

        for (const auto& request : presentationRequests) {
            std::size_t factCount = 0;
            for (const auto& fact : acquired) {
                factCount += fact.target == request.target ? 1U : 0U;
            }
            for (const auto& fact : unavailable) {
                factCount += fact.target == request.target ? 1U : 0U;
            }
            for (const auto& fact : failed) {
                factCount += fact.target == request.target ? 1U : 0U;
            }
            if (factCount != 1U) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Presentation batch did not return exactly one fact per requested target",
                    ErrorSubsystem::Application);
            }
        }
        for (const auto& fact : acquired) {
            if (!WasRequested(fact.target)) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Presentation batch acquired an unrequested target",
                                         ErrorSubsystem::Application);
            }
        }
        for (const auto& fact : unavailable) {
            if (!WasRequested(fact.target)) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Presentation batch reported an unrequested target",
                                         ErrorSubsystem::Application);
            }
        }
        for (const auto& fact : failed) {
            if (!WasRequested(fact.target)) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Presentation batch reported an unrequested acquire failure",
                    ErrorSubsystem::Application);
            }
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto
    ValidateSubmittedOutcomes(std::span<const rhi::PresentationTargetSubmitOutcome> outcomes) const
        -> Result<void> {
        if (outcomes.size() != acquiredTargets.size()) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Submitted target outcome count does not match the acquired target count",
                ErrorSubsystem::Application);
        }
        for (const auto& acquired : acquiredTargets) {
            std::size_t outcomeCount = 0;
            for (const auto& outcome : outcomes) {
                const auto target =
                    std::visit([](const auto& fact) { return fact.target; }, outcome);
                outcomeCount += target == acquired.target ? 1U : 0U;
            }
            if (outcomeCount != 1U) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Submitted batch did not return exactly one outcome per acquired target",
                    ErrorSubsystem::Application);
            }
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto DispatchInactiveSupplementalReport(
        std::span<const rhi::UnavailablePresentationTarget> unavailable,
        std::span<const rhi::FailedPresentationTargetAcquire> failed) -> Result<void> {
        if (supplemental == nullptr) {
            return Result<void>::Ok();
        }
        SupplementalFrameInactive report;
        for (const auto& fact : unavailable) {
            if (IsSupplementalTarget(fact.target)) {
                report.unavailable.push_back(fact);
            }
        }
        for (const auto& fact : failed) {
            if (IsSupplementalTarget(fact.target)) {
                report.failedAcquires.push_back(fact);
            }
        }
        const SupplementalFrameOutcome result{std::move(report)};
        return supplemental->OnSupplementalFrameOutcome(context, result);
    }

    [[nodiscard]] auto DispatchSubmittedSupplementalReport(
        rhi::GpuProgressValue progress,
        std::span<const rhi::PresentationTargetSubmitOutcome> outcomes) -> Result<void> {
        if (supplemental == nullptr) {
            return Result<void>::Ok();
        }
        SupplementalFrameSubmitted report;
        report.progress = progress;
        for (const auto& fact : unavailableTargets) {
            if (IsSupplementalTarget(fact.target)) {
                report.unavailable.push_back(fact);
            }
        }
        for (const auto& fact : failedAcquires) {
            if (IsSupplementalTarget(fact.target)) {
                report.failedAcquires.push_back(fact);
            }
        }
        for (const auto& outcome : outcomes) {
            const auto target = std::visit([](const auto& fact) { return fact.target; }, outcome);
            if (IsSupplementalTarget(target)) {
                report.outcomes.push_back(outcome);
            }
        }
        const SupplementalFrameOutcome result{std::move(report)};
        return supplemental->OnSupplementalFrameOutcome(context, result);
    }

    static void MergePostFrameFailure(std::optional<Error>& root, Error failure) {
        if (root.has_value()) {
            *root = std::move(*root).WithRelated(std::move(failure));
        } else {
            root = std::move(failure);
        }
    }

    template <typename Call> auto MeasureWait(std::size_t index, Call&& call) {
        if (frameTiming == nullptr)
            return call();
        const auto begin = platform::ReadMonotonicTimeNs();
        auto outcome = call();
        const auto end = platform::ReadMonotonicTimeNs();
        (*frameTiming->waits)[index] = {
            .offsetNs = begin - frameTiming->startNs,
            .durationNs = end - begin,
        };
        return outcome;
    }

    [[nodiscard]] auto ServiceRetirementsPollOnly() -> Result<void> {
        auto serviced =
            device.ServicePresentationRetirements(rhi::PresentationRetirementServiceMode::PollOnly);
        if (serviced.IsErr()) {
            return Result<void>::Err(std::move(serviced).TakeError());
        }
        // DrainRequired is a device-frozen diagnostic, not permission to block inside a product
        // frame. The supplemental owner retains its Window until an explicit safe drain point.
        return Result<void>::Ok();
    }

    [[nodiscard]] auto BeginPath() -> Result<void> {
        if (!context.primaryPresentationTarget.IsValid()) {
            phase = Phase::Aborted;
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Render frame transaction requires an explicit primary presentation target",
                ErrorSubsystem::Application);
        }
        if (supplemental != nullptr && context.platform == nullptr) {
            phase = Phase::Aborted;
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Supplemental presentation path requires the Application Platform owner",
                ErrorSubsystem::Application);
        }
        if (lifecycle != nullptr) {
            auto lifecycleBegin = lifecycle->BeginFrame(context);
            if (lifecycleBegin.IsErr()) {
                phase = Phase::Aborted;
                auto error = std::move(lifecycleBegin)
                                 .TakeError()
                                 .WithContext("Render lifecycle BeginFrame failed");
                if (error.Code() == ErrorCode::DeviceLost || device.IsDeviceLost())
                    lifecycle->AnnotateFrameFailure(error, FrameFailureKind::DeviceRemoved);
                return Result<void>::Err(std::move(error));
            }
        }
        phase = Phase::PathActive;
        return Result<void>::Ok();
    }

    struct BatchRecording {
        rhi::CommandList* list = nullptr;
        rhi::QueuePoint point;
    };

    struct BatchWaits {
        std::array<rhi::QueuePoint, rhi::kGpuQueueCount> points;
        std::size_t count = 0;

        auto Span() const noexcept -> std::span<const rhi::QueuePoint> {
            return {points.data(), count};
        }

        void Include(rhi::QueuePoint point, rhi::GpuQueueClass queue) noexcept {
            if (point.value == 0 || point.queue == queue)
                return;
            for (std::size_t i = 0; i < count; ++i) {
                if (points[i].queue == point.queue) {
                    if (point.value > points[i].value)
                        points[i] = point;
                    return;
                }
            }
            points[count++] = point;
        }
    };

    [[nodiscard]] auto WaitsFor(frame_graph::Graph& graph, const frame_graph::QueuePlan& plan,
                                const frame_graph::QueueBatch& batch) const -> BatchWaits {
        BatchWaits waits;
        for (const auto pred : batch.predecessors)
            waits.Include(recordings[pred].point, batch.queue);
        // A queue-family acquire waits directly on the release timeline. The DAG can
        // otherwise omit a transitively covered producer edge.
        for (const auto& handoff : plan.syncPoints)
            if (handoff.consumerBatch == batch.batchId && handoff.exclusiveHandoff)
                waits.Include(recordings[handoff.producerBatch].point, batch.queue);
        const auto& compile = graph.GetCompilePlan().Unwrap().get();
        for (const auto& release : graph.GetBuilder().SubmittedReleases()) {
            const auto* resource = frame_graph::FindResourceRecord(compile, release.resource);
            const auto first = resource->lifetimeInterval.firstUsePassIndex;
            if (first != frame_graph::kInvalidPassIndex && plan.passBatches[first] == batch.batchId)
                waits.Include(release.point, batch.queue);
        }
        return waits;
    }

    [[nodiscard]] auto RecordAuxiliaryBatches(frame_graph::Graph& graph,
                                              const frame_graph::CompilePlan& plan,
                                              rhi::FrameResourceContext frame) -> Result<void> {
        const auto& queue = plan.queuePlan;
        if (queue.batches.back().queue != rhi::GpuQueueClass::Graphics)
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "The last product frame batch must own presentation",
                                     ErrorSubsystem::Application);
        recordings.resize(queue.batches.size());
        for (const auto& batch : queue.batches) {
            if (batch.batchId == queue.batches.back().batchId)
                break;
            auto& recording = recordings[batch.batchId];
            DUCT_TRY_ASSIGN(recording.list, device.AcquireQueueCommandList(batch.queue));
            DUCT_TRY(recording.list->Begin());
            std::optional<frame_graph::PassTimestamps> timing;
            if (timer) {
                DUCT_TRY_ASSIGN(timing, timer->BeginBatch(frame, batch, *recording.list));
            }
            DUCT_TRY(graph.ExecuteBatch(device, batch.batchId, *recording.list, physicalization,
                                        timing ? &*timing : nullptr));
            if (timer)
                DUCT_TRY(timer->EndBatch(frame, *recording.list));
            DUCT_TRY(recording.list->End());
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto SubmitAuxiliaryBatches(frame_graph::Graph& graph,
                                              const frame_graph::QueuePlan& plan,
                                              rhi::FrameResourceContext frame)
        -> Result<std::optional<Error>> {
        for (const auto& batch : plan.batches) {
            if (batch.batchId == plan.batches.back().batchId)
                break;
            auto& recording = recordings[batch.batchId];
            const auto waits = WaitsFor(graph, plan, batch);
            DUCT_TRY_ASSIGN(auto outcome, device.SubmitQueueBatch(batch.queue, {&recording.list, 1},
                                                                  waits.Span()));
            recording.list = nullptr;
            if (auto* unknown = std::get_if<rhi::UntrackableSubmission>(&outcome)) {
                return Result<std::optional<Error>>::Ok(std::move(*unknown).TakeError());
            }
            recording.point = std::get<rhi::QueuePoint>(outcome);
            device.RetainFrameBatch(frameResource->frameSlot, recording.point);
            submittedPrefix = rhi::Join(submittedPrefix, rhi::FrontierAt(recording.point));
            if (timer)
                timer->CommitBatch(frame, batch.batchId, recording.point,
                                   static_cast<std::uint32_t>(waits.count));
            auto settled = graph.NotifyBatchSubmitted(batch.batchId, recording.point);
            if (settled.IsErr())
                return Result<std::optional<Error>>::Err(std::move(settled).TakeError());
        }
        return Result<std::optional<Error>>::Ok(std::nullopt);
    }

    [[nodiscard]] auto FailUntrackableBatch(Error error) -> Result<FrameOutcome> {
        phase = Phase::SubmittedUntrackable;
        if (lifecycle)
            lifecycle->AnnotateFrameFailure(error, FrameFailureKind::SubmissionUntrackable);
        for (auto& recorded : recordings) {
            if (recorded.list) {
                auto discarded = device.DiscardQueueCommandList(*recorded.list);
                recorded.list = nullptr;
                if (discarded.IsErr())
                    error = std::move(error).WithRelated(std::move(discarded).TakeError());
            }
        }
        if (activeBatch) {
            auto aborted = device.AbortPresentationBatch(std::move(*activeBatch));
            activeBatch.reset();
            if (aborted.IsErr())
                error = std::move(error).WithRelated(std::move(aborted).TakeError());
        }
        if (lifecycle != nullptr) {
            auto confirm = lifecycle->ConfirmFrameGpuSubmission();
            if (confirm.IsErr())
                error = std::move(error).WithRelated(std::move(confirm).TakeError());
            auto notify = lifecycle->NotifySubmittedFrameDeviceLost(
                "GPU submission cannot be tracked safely");
            if (notify.IsErr())
                error = std::move(error).WithRelated(std::move(notify).TakeError());
        }
        phase = Phase::DeviceLost;
        return Result<FrameOutcome>::Err(std::move(error));
    }

    [[nodiscard]] auto Run() -> Result<FrameOutcome> {
        if (phase != Phase::PathActive) {
            return Result<FrameOutcome>::Err(
                ErrorCode::InvalidState, "Render frame transaction Run requires PathActive phase",
                ErrorSubsystem::Application);
        }

        context.recordsFrameQueueBatches = true;
        auto tickResult = path.Tick(context);
        if (tickResult.IsErr()) {
            auto error =
                std::move(tickResult)
                    .TakeError()
                    .WithContext("Render path '" + std::string(path.Name()) + "' tick failed");
            return AbortUnsubmitted(std::move(error), render::FrameAbortReason::ValidationFailed);
        }
        if (auto recovered = path.TakeRecoverableFrameFailure(); recovered.has_value()) {
            return CompleteRecoverableUnsubmitted(
                std::move(*recovered)
                    .WithContext("Render path '" + std::string(path.Name()) +
                                 "' recovered its frame-local failure"),
                render::FrameAbortReason::ValidationFailed);
        }

        auto collectResult = CollectPresentationTargets();
        if (collectResult.IsErr()) {
            return AbortUnsubmitted(
                std::move(collectResult)
                    .TakeError()
                    .WithContext("Supplemental presentation target collection failed"),
                render::FrameAbortReason::ValidationFailed);
        }

        auto retirementService = ServiceRetirementsPollOnly();
        if (retirementService.IsErr()) {
            return AbortUnsubmitted(
                std::move(retirementService)
                    .TakeError()
                    .WithContext("Pre-frame presentation retirement service failed"),
                render::FrameAbortReason::ValidationFailed);
        }

        if (physicalizationService != nullptr) {
            auto rollbackToken = AcquireRollbackProof(device);
            if (rollbackToken.IsErr()) {
                auto error = std::move(rollbackToken)
                                 .TakeError()
                                 .WithContext("Physicalized frame rollback token creation failed "
                                              "before RHI presentation batch");
                return AbortUnsubmitted(std::move(error),
                                        render::FrameAbortReason::ValidationFailed);
            }
            physicalizeRollbackToken = rollbackToken.Unwrap();
        }

        auto beginResult =
            MeasureWait(0, [&] { return device.BeginPresentationBatch(presentationRequests); });
        if (beginResult.IsErr()) {
            auto error =
                std::move(beginResult).TakeError().WithContext("RHI BeginPresentationBatch failed");
            const auto abortReason = error.Code() == ErrorCode::DeviceLost
                                         ? render::FrameAbortReason::DeviceLost
                                         : render::FrameAbortReason::ValidationFailed;
            return AbortUnsubmitted(std::move(error), abortReason);
        }

        auto beginOutcome = std::move(beginResult).Unwrap();
        if (auto* inactive = std::get_if<rhi::PresentationBatchInactive>(&beginOutcome)) {
            return CompleteInactiveBatch(std::move(*inactive));
        }

        auto active = std::get<rhi::PresentationBatchActive>(std::move(beginOutcome));
        activeBatch.emplace(std::move(active.batch));
        acquiredTargets = std::move(active.acquired);
        unavailableTargets = std::move(active.unavailable);
        failedAcquires = std::move(active.failed);
        phase = Phase::RhiActive;

        auto factsValid =
            ValidateTargetFactSet(acquiredTargets, unavailableTargets, failedAcquires);
        if (factsValid.IsErr()) {
            return AbortUnsubmitted(
                std::move(factsValid)
                    .TakeError()
                    .WithContext("Active presentation batch returned an invalid target fact set"),
                render::FrameAbortReason::ValidationFailed);
        }
        if (active.frame.framesInFlight == 0 || active.frame.frameSerial == 0 ||
            active.frame.frameSlot >= active.frame.framesInFlight) {
            return AbortUnsubmitted(
                Error(ErrorCode::InvalidState,
                      "Active presentation batch returned an invalid frame-resource context",
                      ErrorSubsystem::Application),
                render::FrameAbortReason::ValidationFailed);
        }
        frameResource = FrameResourceContext{
            .frameSlot = active.frame.frameSlot,
            .framesInFlight = active.frame.framesInFlight,
            .frameSerial = active.frame.frameSerial,
        };

        if (lifecycle != nullptr) {
            auto bindFrameResource = lifecycle->BindFrameResourceContext(*frameResource);
            if (bindFrameResource.IsErr()) {
                auto error = std::move(bindFrameResource)
                                 .TakeError()
                                 .WithContext("Render lifecycle frame resource binding failed");
                return AbortUnsubmitted(std::move(error),
                                        render::FrameAbortReason::ValidationFailed);
            }
            auto acquireResult = lifecycle->AcquireFrameOutputs(context);
            if (acquireResult.IsErr()) {
                auto error = std::move(acquireResult)
                                 .TakeError()
                                 .WithContext("Render lifecycle AcquireOutputs failed");
                return AbortUnsubmitted(std::move(error),
                                        render::FrameAbortReason::ValidationFailed);
            }
        }

        rhi::CommandList* cmdList = nullptr;
        std::optional<frame_graph::PassTimestamps> timestamps;
        frame_graph::Graph graph;
        const frame_graph::QueuePlan* queues = nullptr;
        {
            DUCT_PROFILE_SCOPE("Record commands", duct::profiler::Owner::Scene);
            if (lifecycle != nullptr) {
                auto graphBegin = lifecycle->BeginFrameGraphBuild(context);
                if (graphBegin.IsErr()) {
                    auto error = std::move(graphBegin)
                                     .TakeError()
                                     .WithContext("Render lifecycle BeginGraphBuild failed");
                    return AbortUnsubmitted(std::move(error),
                                            render::FrameAbortReason::ValidationFailed);
                }
            }
            RenderPathFrameContext frameContext{
                .engine = context,
                .frameGraph = graph,
                .renderFrameResource = frameResource,
                .acquiredPresentationTargets = acquiredTargets,
                .unavailablePresentationTargets = unavailableTargets,
                .failedPresentationTargets = failedAcquires,
                .unsubmittedRetirementToken = physicalizeRollbackToken,
            };
            auto graphBuildResult = [&] {
                DUCT_PROFILE_SCOPE("Build frame graph", duct::profiler::Owner::Scene);
                return path.BuildFrameGraph(frameContext);
            }();
            if (graphBuildResult.IsErr()) {
                auto error = std::move(graphBuildResult)
                                 .TakeError()
                                 .WithContext("Render path '" + std::string(path.Name()) +
                                              "' graph build failed");
                return AbortUnsubmitted(std::move(error),
                                        render::FrameAbortReason::ValidationFailed);
            }

            if (frameContext.swapchainResizeTransition) {
                return CompleteSwapchainResizeTransition(*frameContext.swapchainResizeTransition);
            }

            if (auto recovered = path.TakeRecoverableFrameFailure(); recovered.has_value()) {
                return CompleteRecoverableUnsubmitted(
                    std::move(*recovered)
                        .WithContext("Render path '" + std::string(path.Name()) +
                                     "' recovered its graph-build failure"),
                    render::FrameAbortReason::ValidationFailed);
            }

            auto compileResult = [&] {
                DUCT_PROFILE_SCOPE("Compile frame graph", duct::profiler::Owner::Scene);
                return graph.Compile(device.GetQueueTopology());
            }();
            if (compileResult.IsErr()) {
                auto error =
                    std::move(compileResult).TakeError().WithContext("FrameGraph::Compile failed");
                return AbortUnsubmitted(std::move(error),
                                        render::FrameAbortReason::ValidationFailed);
            }
            phase = Phase::GraphCompiled;

            auto requiresPhysicalization = graph.RequiresTransientPhysicalization();
            if (requiresPhysicalization.IsErr()) {
                auto error =
                    std::move(requiresPhysicalization)
                        .TakeError()
                        .WithContext("FrameGraph physicalization requirement query failed");
                return AbortUnsubmitted(std::move(error),
                                        render::FrameAbortReason::ValidationFailed);
            }
            if (requiresPhysicalization.Unwrap() && physicalizationService == nullptr) {
                const auto message =
                    std::holds_alternative<ManagedImportedFrameServices>(runtime.Services())
                        ? "Managed imported render path built a FrameGraph that requires "
                          "physicalization"
                        : "Lab/test render path built a FrameGraph that requires physicalization";
                return AbortUnsubmitted(
                    Error{ErrorCode::InvalidData, message, ErrorSubsystem::Application},
                    render::FrameAbortReason::ValidationFailed);
            }

            if (physicalizationService != nullptr) {
                if (!physicalizeRollbackToken.has_value()) {
                    return AbortUnsubmitted(Error{ErrorCode::InvalidData,
                                                  "Physicalized frame rollback token was not "
                                                  "created before the RHI batch",
                                                  ErrorSubsystem::Application},
                                            render::FrameAbortReason::ValidationFailed);
                }
                auto physicalizeResult = [&] {
                    DUCT_PROFILE_SCOPE("Physicalize frame graph", duct::profiler::Owner::Scene);
                    return physicalizationService->PhysicalizeFrameGraph(graph, *frameResource,
                                                                         *physicalizeRollbackToken);
                }();
                if (physicalizeResult.IsErr()) {
                    auto error = std::move(physicalizeResult)
                                     .TakeError()
                                     .WithContext("FrameGraph physicalization failed");
                    return AbortUnsubmitted(std::move(error),
                                            render::FrameAbortReason::ValidationFailed);
                }
                physicalization = std::move(physicalizeResult).Unwrap();
                physicalizationNeedsSettlement = true;
            }
            phase = Phase::ResourcesReady;
            const auto& compile = graph.GetCompilePlan().Unwrap().get();
            if (timer) {
                auto timing = timer->PrepareFrame(active.frame);
                if (timing.IsErr())
                    return AbortUnsubmitted(std::move(timing).TakeError(),
                                            render::FrameAbortReason::ValidationFailed);
            }
            if (!compile.queuePlan.batches.empty()) {
                queues = &compile.queuePlan;
                auto recorded = RecordAuxiliaryBatches(graph, compile, active.frame);
                if (recorded.IsErr())
                    return AbortUnsubmitted(std::move(recorded).TakeError(),
                                            render::FrameAbortReason::ValidationFailed);
            }

            auto cmdListResult = device.BeginCommandList();
            if (cmdListResult.IsErr()) {
                auto error =
                    std::move(cmdListResult).TakeError().WithContext("RHI BeginCommandList failed");
                return AbortUnsubmitted(std::move(error),
                                        render::FrameAbortReason::ValidationFailed);
            }
            cmdList = cmdListResult.Unwrap();
            auto recBegin = cmdList->Begin();
            if (recBegin.IsErr()) {
                auto error =
                    std::move(recBegin).TakeError().WithContext("CommandList::Begin failed");
                return AbortUnsubmitted(std::move(error),
                                        render::FrameAbortReason::ValidationFailed);
            }

            if (timer != nullptr) {
                auto beginTiming = timer->BeginFrame(active.frame, *cmdList);
                if (beginTiming.IsErr()) {
                    return AbortUnsubmitted(std::move(beginTiming).TakeError(),
                                            render::FrameAbortReason::ValidationFailed);
                }
                timestamps = std::move(beginTiming).Unwrap();
            }

            auto executeResult = [&] {
                DUCT_PROFILE_SCOPE("Execute frame graph", duct::profiler::Owner::Scene);
                if (queues != nullptr)
                    return graph.ExecuteBatch(device, queues->batches.back().batchId, *cmdList,
                                              physicalization, timestamps ? &*timestamps : nullptr);
                return graph.Execute(device, *cmdList, physicalization,
                                     timestamps ? &*timestamps : nullptr);
            }();
            if (executeResult.IsErr()) {
                auto error =
                    std::move(executeResult).TakeError().WithContext("FrameGraph::Execute failed");
                return AbortUnsubmitted(std::move(error),
                                        render::FrameAbortReason::ValidationFailed,
                                        "Physicalized frame abort after execute failure failed");
            }

            if (timer != nullptr) {
                auto endTiming = timer->EndFrame(active.frame, *cmdList);
                if (endTiming.IsErr()) {
                    return AbortUnsubmitted(std::move(endTiming).TakeError(),
                                            render::FrameAbortReason::ValidationFailed);
                }
            }
            auto recEnd = cmdList->End();
            if (recEnd.IsErr()) {
                auto error = std::move(recEnd).TakeError().WithContext("CommandList::End failed");
                return AbortUnsubmitted(
                    std::move(error), render::FrameAbortReason::ValidationFailed,
                    "Physicalized frame abort after command recording failure failed");
            }
        }

        if (lifecycle != nullptr) {
            auto lifecyclePrepare = lifecycle->PrepareFrameSubmission();
            if (lifecyclePrepare.IsErr()) {
                auto error = std::move(lifecyclePrepare)
                                 .TakeError()
                                 .WithContext("Render lifecycle submission preparation failed");
                return AbortUnsubmitted(
                    std::move(error), render::FrameAbortReason::ValidationFailed,
                    "Physicalized frame abort after lifecycle prepare failure failed");
            }
        }
        phase = Phase::SubmissionPrepared;

        BatchWaits presentationWaits;
        if (queues != nullptr) {
            auto aux = SubmitAuxiliaryBatches(graph, *queues, active.frame);
            if (aux.IsErr()) {
                auto failure = std::move(aux).TakeError();
                if (!submittedPrefix.IsEmpty())
                    return CompleteRecoverableUnsubmitted(
                        std::move(failure), render::FrameAbortReason::ValidationFailed);
                return AbortUnsubmitted(std::move(failure),
                                        render::FrameAbortReason::ValidationFailed);
            }
            if (aux.Unwrap())
                return FailUntrackableBatch(std::move(*aux.Unwrap()));
            if (runtime.beforePresentationAfterAuxiliary && recordings.size() > 1) {
                auto ready = runtime.beforePresentationAfterAuxiliary(
                    recordings[recordings.size() - 2].point, graph.GetCompilePlan().Unwrap().get());
                if (ready.IsErr())
                    return CompleteRecoverableUnsubmitted(
                        std::move(ready).TakeError(), render::FrameAbortReason::ValidationFailed);
            }
            presentationWaits = WaitsFor(graph, *queues, queues->batches.back());
        } else {
            for (const auto& release : graph.GetBuilder().SubmittedReleases())
                presentationWaits.Include(release.point, rhi::GpuQueueClass::Graphics);
        }
        auto submitResult = MeasureWait(1, [&] {
            if (presentationWaits.count != 0)
                return device.SubmitAndPresentAfter(std::move(*activeBatch), *cmdList,
                                                    presentationWaits.Span());
            return device.SubmitAndPresent(std::move(*activeBatch), *cmdList);
        });
        activeBatch.reset();
        if (submitResult.IsErr()) {
            phase = Phase::SubmissionAttemptedNoGpuWork;
            auto error = std::move(submitResult)
                             .TakeError()
                             .WithContext("RHI SubmitAndPresent failed before GPU submission");
            const auto abortReason = error.Code() == ErrorCode::DeviceLost
                                         ? render::FrameAbortReason::DeviceLost
                                         : render::FrameAbortReason::ValidationFailed;
            if (!submittedPrefix.IsEmpty())
                return CompleteRecoverableUnsubmitted(std::move(error), abortReason);
            return AbortUnsubmitted(std::move(error), abortReason,
                                    "Physicalized frame abort failed");
        }

        auto submitOutcome = std::move(submitResult).Unwrap();
        if (auto* untrackable = std::get_if<rhi::UntrackableSubmission>(&submitOutcome)) {
            return FailUntrackableBatch(std::move(*untrackable).TakeError());
        }

        phase = Phase::SubmittedTrackable;
        auto submitted = std::get<rhi::SubmittedPresentationBatch>(std::move(submitOutcome));
        const rhi::GpuProgressValue submittedProgress = submitted.Progress();
        if (timestamps) {
            const auto count = queues
                                   ? queues->batches.back().passes.size()
                                   : graph.GetCompilePlan().Unwrap().get().execution.passes.size();
            timer->CommitFrame(active.frame, static_cast<std::uint32_t>(count),
                               static_cast<std::uint32_t>(presentationWaits.count));
        }
        if (queues != nullptr) {
            auto settled =
                graph.NotifyBatchSubmitted(queues->batches.back().batchId,
                                           {rhi::GpuQueueClass::Graphics, submittedProgress.value,
                                            device.QueueDeviceGeneration()});
            if (settled.IsErr())
                return FailSubmittedTracking(std::move(settled).TakeError());
        }

        auto targetOutcomes = std::move(submitted).TakeTargetOutcomes();
        auto outcomesValid = ValidateSubmittedOutcomes(targetOutcomes);
        if (outcomesValid.IsErr()) {
            return FailSubmittedTracking(std::move(outcomesValid).TakeError());
        }
        const rhi::PresentationTargetSubmitOutcome* primaryOutcome = nullptr;
        bool supplementalPresented = false;
        for (const auto& outcome : targetOutcomes) {
            const auto target = std::visit([](const auto& fact) { return fact.target; }, outcome);
            if (target == context.primaryPresentationTarget) {
                primaryOutcome = &outcome;
            } else if (std::holds_alternative<rhi::PresentedTarget>(outcome)) {
                supplementalPresented = true;
            }
        }

        std::optional<Error> primaryFailure;
        FrameOutcome completion = FrameNotPresented{
            .reason = FrameNotPresentedReason::PresentationUnavailableBeforeSubmission,
            .supplementalPresented = supplementalPresented,
        };
        for (const auto& failedAcquire : failedAcquires) {
            if (failedAcquire.target == context.primaryPresentationTarget) {
                primaryFailure = failedAcquire.failure;
            }
        }
        if (primaryOutcome != nullptr &&
            std::holds_alternative<rhi::PresentedTarget>(*primaryOutcome)) {
            const auto* presented = std::get_if<rhi::PresentedTarget>(primaryOutcome);
            if (presented->width == 0 || presented->height == 0) {
                return FailSubmittedTracking(Error(ErrorCode::InvalidState,
                                                   "Primary PresentedTarget carried a zero extent",
                                                   ErrorSubsystem::Application));
            }
            completion = FramePresented{
                .presentedExtent =
                    FramebufferExtent{
                        .width = presented->width,
                        .height = presented->height,
                    },
            };
        } else if (primaryOutcome != nullptr &&
                   std::holds_alternative<rhi::NotPresentedTarget>(*primaryOutcome)) {
            const auto* notPresented = std::get_if<rhi::NotPresentedTarget>(primaryOutcome);
            completion = FrameNotPresented{
                .reason = MapNotPresentedReason(notPresented->reason),
                .supplementalPresented = supplementalPresented,
            };
        } else if (primaryOutcome != nullptr) {
            const auto* failed = std::get_if<rhi::FailedPresentationTarget>(primaryOutcome);
            DUCT_ASSERT(failed != nullptr, "Unknown primary presentation outcome");
            primaryFailure = failed->failure;
        }

        if (lifecycle != nullptr) {
            auto confirm = lifecycle->ConfirmFrameGpuSubmission();
            if (confirm.IsErr()) {
                auto error = std::move(confirm).TakeError().WithContext(
                    "Render lifecycle GPU submission confirmation failed");
                if (primaryFailure.has_value()) {
                    error = std::move(error).WithRelated(std::move(*primaryFailure));
                }
                lifecycle->AnnotateFrameFailure(error, FrameFailureKind::SubmissionUntrackable);
                auto notify = lifecycle->NotifySubmittedFrameDeviceLost(
                    "RHI reported submission but lifecycle confirmation failed");
                if (notify.IsErr()) {
                    error = std::move(error).WithRelated(std::move(notify).TakeError().WithContext(
                        "Lifecycle device-lost notification failed"));
                }
                phase = Phase::DeviceLost;
                return Result<FrameOutcome>::Err(std::move(error));
            }
        }

        if (physicalizationNeedsSettlement) {
            auto retirementToken =
                BuildSubmittedFrameToken(device, *frameResource, submittedProgress);
            if (retirementToken.IsErr()) {
                return FailSubmittedTracking(
                    std::move(retirementToken)
                        .TakeError()
                        .WithContext(
                            "Physicalized frame submitted but retirement token creation failed"));
            }
            retirementToken.Unwrap().frontier =
                rhi::Join(retirementToken.Unwrap().frontier, submittedPrefix);
            physicalizationNeedsSettlement = false;
            auto physicalizedSubmit = physicalizationService->SubmitPhysicalizedFrame(
                *frameResource, retirementToken.Unwrap());
            if (physicalizedSubmit.IsErr()) {
                return FailSubmittedTracking(
                    std::move(physicalizedSubmit)
                        .TakeError()
                        .WithContext("Physicalized frame submit tracking failed after successful "
                                     "RHI submission"));
            }
        }

        const bool wasPresented = std::holds_alternative<FramePresented>(completion);
        if (lifecycle != nullptr && wasPresented) {
            auto presentResult = lifecycle->PresentFrame();
            if (presentResult.IsErr()) {
                auto error = std::move(presentResult)
                                 .TakeError()
                                 .WithContext("Render lifecycle Present failed");
                if (error.Code() == ErrorCode::DeviceLost || device.IsDeviceLost())
                    lifecycle->AnnotateFrameFailure(error, FrameFailureKind::DeviceRemoved);
                auto retire = lifecycle->RetireFrame();
                if (retire.IsErr()) {
                    error = std::move(error).WithRelated(std::move(retire).TakeError().WithContext(
                        "Render lifecycle cleanup after Present failure failed"));
                    phase = Phase::DeviceLost;
                } else {
                    phase = Phase::Retired;
                }
                return Result<FrameOutcome>::Err(std::move(error));
            }
        }

        if (lifecycle != nullptr) {
            auto retireResult = lifecycle->RetireFrame();
            if (retireResult.IsErr()) {
                auto error = std::move(retireResult)
                                 .TakeError()
                                 .WithContext("Render lifecycle RetireFrame failed");
                if (primaryFailure.has_value()) {
                    error = std::move(error).WithRelated(std::move(*primaryFailure));
                }
                lifecycle->AnnotateFrameFailure(
                    error, error.Code() == ErrorCode::DeviceLost || device.IsDeviceLost()
                               ? FrameFailureKind::DeviceRemoved
                               : FrameFailureKind::SubmissionUntrackable);
                phase = Phase::DeviceLost;
                return Result<FrameOutcome>::Err(std::move(error));
            }
        }
        phase = Phase::Retired;

        std::optional<Error> postFrameFailure;
        auto supplementalReport =
            DispatchSubmittedSupplementalReport(submittedProgress, targetOutcomes);
        if (supplementalReport.IsErr()) {
            MergePostFrameFailure(postFrameFailure,
                                  std::move(supplementalReport)
                                      .TakeError()
                                      .WithContext("Supplemental submitted-frame report failed"));
        }
        auto retirementServiceAfterSubmit = ServiceRetirementsPollOnly();
        if (retirementServiceAfterSubmit.IsErr()) {
            MergePostFrameFailure(
                postFrameFailure,
                std::move(retirementServiceAfterSubmit)
                    .TakeError()
                    .WithContext("Post-submit presentation retirement service failed"));
        }

        if (primaryFailure.has_value()) {
            auto error =
                std::move(*primaryFailure)
                    .WithContext("Primary presentation target failed after GPU submission");
            if (postFrameFailure.has_value()) {
                error = std::move(error).WithRelated(std::move(*postFrameFailure));
            }
            if (lifecycle && (error.Code() == ErrorCode::DeviceLost || device.IsDeviceLost()))
                lifecycle->AnnotateFrameFailure(error, FrameFailureKind::DeviceRemoved);
            return Result<FrameOutcome>::Err(std::move(error));
        }
        if (postFrameFailure.has_value()) {
            if (lifecycle &&
                (postFrameFailure->Code() == ErrorCode::DeviceLost || device.IsDeviceLost()))
                lifecycle->AnnotateFrameFailure(*postFrameFailure, FrameFailureKind::DeviceRemoved);
            return Result<FrameOutcome>::Err(std::move(*postFrameFailure));
        }
        return Result<FrameOutcome>::Ok(std::move(completion));
    }

    [[nodiscard]] auto CompleteInactiveBatch(rhi::PresentationBatchInactive inactive)
        -> Result<FrameOutcome> {
        auto factsValid = ValidateTargetFactSet(std::span<const rhi::AcquiredPresentationTarget>{},
                                                inactive.unavailable, inactive.failed);
        if (factsValid.IsErr()) {
            return AbortUnsubmitted(
                std::move(factsValid)
                    .TakeError()
                    .WithContext("Inactive presentation batch returned invalid target facts"),
                render::FrameAbortReason::ResizeRequired);
        }

        bool primaryUnavailable = false;
        std::optional<Error> primaryFailure;
        for (const auto& unavailable : inactive.unavailable) {
            primaryUnavailable =
                primaryUnavailable || unavailable.target == context.primaryPresentationTarget;
        }
        for (const auto& failed : inactive.failed) {
            if (failed.target == context.primaryPresentationTarget) {
                primaryFailure = failed.failure;
            }
        }
        if (!primaryUnavailable && !primaryFailure.has_value()) {
            return AbortUnsubmitted(
                Error(ErrorCode::InvalidState,
                      "Inactive presentation batch omitted the primary target fact",
                      ErrorSubsystem::Application),
                render::FrameAbortReason::ResizeRequired);
        }

        if (lifecycle && primaryFailure &&
            (primaryFailure->Code() == ErrorCode::DeviceLost || device.IsDeviceLost()))
            lifecycle->AnnotateFrameFailure(*primaryFailure, FrameFailureKind::DeviceRemoved);
        Result<void> lifecycleAbort = Result<void>::Ok();
        if (lifecycle != nullptr) {
            lifecycleAbort = lifecycle->AbortFrame(render::FrameAbortReason::ResizeRequired);
        }
        physicalizeRollbackToken.reset();
        phase = Phase::Aborted;

        std::optional<Error> postFrameFailure;
        auto supplementalReport =
            DispatchInactiveSupplementalReport(inactive.unavailable, inactive.failed);
        if (supplementalReport.IsErr()) {
            MergePostFrameFailure(postFrameFailure,
                                  std::move(supplementalReport)
                                      .TakeError()
                                      .WithContext("Supplemental inactive-frame report failed"));
        }
        auto retirementServiceAfterInactive = ServiceRetirementsPollOnly();
        if (retirementServiceAfterInactive.IsErr()) {
            MergePostFrameFailure(
                postFrameFailure,
                std::move(retirementServiceAfterInactive)
                    .TakeError()
                    .WithContext("Post-inactive presentation retirement service failed"));
        }

        if (lifecycleAbort.IsErr()) {
            auto error = std::move(lifecycleAbort)
                             .TakeError()
                             .WithContext("Inactive presentation batch lifecycle cleanup failed");
            if (primaryFailure.has_value()) {
                error = std::move(error).WithRelated(std::move(*primaryFailure));
            }
            if (postFrameFailure.has_value()) {
                error = std::move(error).WithRelated(std::move(*postFrameFailure));
            }
            return Result<FrameOutcome>::Err(std::move(error));
        }
        if (primaryFailure.has_value()) {
            auto error = std::move(*primaryFailure)
                             .WithContext("Primary presentation target acquire failed");
            if (postFrameFailure.has_value()) {
                error = std::move(error).WithRelated(std::move(*postFrameFailure));
            }
            return Result<FrameOutcome>::Err(std::move(error));
        }
        if (postFrameFailure.has_value()) {
            return Result<FrameOutcome>::Err(std::move(*postFrameFailure));
        }
        return Result<FrameOutcome>::Ok(FrameNotPresented{
            .reason = FrameNotPresentedReason::PresentationUnavailableBeforeSubmission,
        });
    }

    [[nodiscard]] auto AbortUnsubmitted(Error root, render::FrameAbortReason lifecycleReason,
                                        std::string_view physicalizedAbortContext = {})
        -> Result<FrameOutcome> {
        auto cleanup =
            CleanupUnsubmitted(std::move(root), lifecycleReason, physicalizedAbortContext);
        return Result<FrameOutcome>::Err(std::move(cleanup.diagnostic));
    }

    [[nodiscard]] auto CompleteRecoverableUnsubmitted(Error diagnostic,
                                                      render::FrameAbortReason lifecycleReason)
        -> Result<FrameOutcome> {
        if (diagnostic.Code() == ErrorCode::DeviceLost || device.IsDeviceLost()) {
            return AbortUnsubmitted(std::move(diagnostic), render::FrameAbortReason::DeviceLost);
        }
        auto cleanup = CleanupUnsubmitted(std::move(diagnostic), lifecycleReason, {});
        if (cleanup.cleanupFailed) {
            return Result<FrameOutcome>::Err(std::move(cleanup.diagnostic));
        }
        const std::string formatted = FormatError(cleanup.diagnostic);
        DUCT_LOG_ERROR(kLogCategory, "Recoverable unsubmitted render frame aborted: %s",
                       formatted.c_str());
        return Result<FrameOutcome>::Ok(FrameNotPresented{
            .reason = FrameNotPresentedReason::RecoverableRenderPathFailure,
        });
    }

    [[nodiscard]] auto CompleteSwapchainResizeTransition(const SwapchainResizeTransition& resize)
        -> Result<FrameOutcome> {
        const std::string message = "Scene swapchain resized after extraction: " +
                                    std::to_string(resize.snapshotExtent.width) + "x" +
                                    std::to_string(resize.snapshotExtent.height) + " -> " +
                                    std::to_string(resize.acquiredExtent.width) + "x" +
                                    std::to_string(resize.acquiredExtent.height);
        const bool alreadyLost = device.IsDeviceLost();
        auto cleanup = CleanupUnsubmitted(
            Error(ErrorCode::SwapchainOutOfDate, message, ErrorSubsystem::Application),
            alreadyLost ? render::FrameAbortReason::DeviceLost
                        : render::FrameAbortReason::ResizeRequired,
            {});
        if (alreadyLost || device.IsDeviceLost()) {
            return Result<FrameOutcome>::Err(
                Error(ErrorCode::DeviceLost, "Device lost while discarding the resize transition",
                      ErrorSubsystem::Rendering)
                    .WithRelated(std::move(cleanup.diagnostic)));
        }
        if (cleanup.cleanupFailed) {
            return Result<FrameOutcome>::Err(std::move(cleanup.diagnostic));
        }
        DUCT_LOG_DEBUG(kLogCategory, "%s", message.c_str());
        return Result<FrameOutcome>::Ok(FrameNotPresented{
            .reason = FrameNotPresentedReason::RecoverableRenderPathFailure,
        });
    }

    [[nodiscard]] auto CleanupUnsubmitted(Error root, render::FrameAbortReason lifecycleReason,
                                          std::string_view physicalizedAbortContext)
        -> UnsubmittedCleanupOutcome {
        bool cleanupFailed = false;
        const auto abortPlan = ResolveAbortPlan(phase);
        for (auto& recorded : recordings) {
            if (recorded.list) {
                auto discarded = device.DiscardQueueCommandList(*recorded.list);
                recorded.list = nullptr;
                if (discarded.IsErr()) {
                    cleanupFailed = true;
                    root = std::move(root).WithRelated(std::move(discarded).TakeError());
                }
            }
        }

        if (abortPlan.abortRhiBatch) {
            if (!activeBatch.has_value()) {
                cleanupFailed = true;
                root = std::move(root).WithRelated(
                    Error(ErrorCode::InvalidState,
                          "Render-frame cleanup expected an active presentation batch",
                          ErrorSubsystem::Application));
            } else {
                auto abort = device.AbortPresentationBatch(std::move(*activeBatch));
                activeBatch.reset();
                if (abort.IsErr()) {
                    cleanupFailed = true;
                    root = std::move(root).WithRelated(std::move(abort).TakeError().WithContext(
                        "RHI presentation-batch abort failed"));
                }
            }
        }

        if (abortPlan.abortPhysicalizedResources && physicalizationNeedsSettlement) {
            physicalizationNeedsSettlement = false;
            if (!submittedPrefix.IsEmpty() && physicalization.retirePartialSubmission) {
                auto retired = physicalization.retirePartialSubmission(
                    {.frontier = submittedPrefix, .frameSerial = frameResource->frameSerial});
                if (retired.IsErr()) {
                    cleanupFailed = true;
                    root = std::move(root).WithRelated(std::move(retired).TakeError());
                }
            }
            auto physicalizedAbort = AbortPhysicalized();
            if (physicalizedAbort.IsErr()) {
                cleanupFailed = true;
                root = std::move(root).WithRelated(
                    std::move(physicalizedAbort)
                        .TakeError()
                        .WithContext(std::string(physicalizedAbortContext)));
            }
        }

        if (lifecycle && (lifecycleReason == render::FrameAbortReason::DeviceLost ||
                          root.Code() == ErrorCode::DeviceLost || device.IsDeviceLost()))
            lifecycle->AnnotateFrameFailure(root, FrameFailureKind::DeviceRemoved);
        else if (lifecycle && phase == Phase::SubmissionAttemptedNoGpuWork)
            lifecycle->AnnotateFrameFailure(root, FrameFailureKind::SubmissionRejected);
        Result<void> lifecycleAbort = Result<void>::Ok();
        if (lifecycle != nullptr) {
            switch (abortPlan.lifecycle) {
            case LifecycleAbortKind::None:
                break;
            case LifecycleAbortKind::Early:
                lifecycleAbort = lifecycle->AbortFrame(lifecycleReason);
                break;
            case LifecycleAbortKind::Prepared:
                lifecycleAbort = lifecycle->AbortPreparedFrame(lifecycleReason);
                break;
            }
        }
        if (lifecycleAbort.IsErr()) {
            cleanupFailed = true;
            const auto contextMessage =
                abortPlan.lifecycle == LifecycleAbortKind::Prepared
                    ? "Prepared lifecycle cleanup failed"
                    : "Render lifecycle abort during early render cleanup failed";
            root = std::move(root).WithRelated(
                std::move(lifecycleAbort).TakeError().WithContext(contextMessage));
        }
        physicalizeRollbackToken.reset();
        auto retirementService = ServiceRetirementsPollOnly();
        if (retirementService.IsErr()) {
            cleanupFailed = true;
            root = std::move(root).WithRelated(
                std::move(retirementService)
                    .TakeError()
                    .WithContext("Aborted-frame presentation retirement service failed"));
        }
        phase = Phase::Aborted;
        return UnsubmittedCleanupOutcome{
            .diagnostic = std::move(root),
            .cleanupFailed = cleanupFailed,
        };
    }

    [[nodiscard]] static auto ResolveAbortPlan(Phase abortPhase) noexcept -> AbortPlan {
        switch (abortPhase) {
        case Phase::Created:
            return {};
        case Phase::PathActive:
            return {.lifecycle = LifecycleAbortKind::Early};
        case Phase::RhiActive:
        case Phase::GraphCompiled:
            return {.abortRhiBatch = true, .lifecycle = LifecycleAbortKind::Early};
        case Phase::ResourcesReady:
            return {.abortRhiBatch = true,
                    .abortPhysicalizedResources = true,
                    .lifecycle = LifecycleAbortKind::Early};
        case Phase::SubmissionPrepared:
            return {.abortRhiBatch = true,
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

    [[nodiscard]] auto AbortPhysicalized() -> Result<void> {
        if (physicalizationService == nullptr || !frameResource.has_value() ||
            !physicalizeRollbackToken.has_value()) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Physicalized frame abort requires its creation-time rollback token",
                ErrorSubsystem::Application);
        }
        return physicalizationService->AbortPhysicalizedFrame(*frameResource,
                                                              *physicalizeRollbackToken);
    }

    [[nodiscard]] auto FailSubmittedTracking(Error root) -> Result<FrameOutcome> {
        if (lifecycle)
            lifecycle->AnnotateFrameFailure(root, FrameFailureKind::SubmissionUntrackable);
        const auto trackingMessage = std::string(root.Message());
        if (lifecycle != nullptr) {
            auto notify = lifecycle->NotifySubmittedFrameDeviceLost(
                "Submitted frame tracking failed after successful RHI submission: " +
                trackingMessage);
            if (notify.IsErr()) {
                root = std::move(root).WithRelated(std::move(notify).TakeError().WithContext(
                    "Lifecycle device-lost notification failed"));
            }
        }
        phase = Phase::DeviceLost;
        return Result<FrameOutcome>::Err(std::move(root));
    }

    [[nodiscard]] auto IsTerminal() const noexcept -> bool {
        return phase == Phase::Retired || phase == Phase::Aborted || phase == Phase::DeviceLost;
    }

    rhi::Device& device;
    RenderPathRuntimeContract& runtime;
    IRenderPath& path;
    ISupplementalPresentationPath* supplemental = nullptr;
    EngineContext& context;
    GpuFrameTimer* timer = nullptr;
    FrameTiming* frameTiming = nullptr;
    IFrameLifecyclePath* lifecycle = nullptr;
    IFramePhysicalizationPath* physicalizationService = nullptr;
    Phase phase = Phase::Created;
    std::optional<rhi::PresentationBatch> activeBatch;
    std::vector<rhi::AcquiredPresentationTarget> acquiredTargets;
    std::vector<rhi::UnavailablePresentationTarget> unavailableTargets;
    std::vector<rhi::FailedPresentationTargetAcquire> failedAcquires;
    std::vector<rhi::PresentationTargetHandle> supplementalTargets;
    std::vector<rhi::PresentationTargetRequest> presentationRequests;
    std::optional<FrameResourceContext> frameResource;
    std::optional<rhi::GpuRetirementToken> physicalizeRollbackToken;
    frame_graph::Physicalization physicalization;
    std::vector<BatchRecording> recordings;
    rhi::GpuFrontier submittedPrefix;
    bool physicalizationNeedsSettlement = false;
};

auto RenderFrameTransaction::Begin(rhi::Device& device,
                                   RenderPathRuntimeContract& renderPathRuntime,
                                   EngineContext& context, GpuFrameTimer* timer,
                                   FrameTiming* frameTiming) -> Result<RenderFrameTransaction> {
    auto impl = std::make_unique<Impl>(device, renderPathRuntime, context, timer, frameTiming);
    DUCT_TRY(impl->BeginPath());
    return Result<RenderFrameTransaction>::Ok(RenderFrameTransaction(std::move(impl)));
}

RenderFrameTransaction::RenderFrameTransaction(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl)) {}

RenderFrameTransaction::~RenderFrameTransaction() = default;
RenderFrameTransaction::RenderFrameTransaction(RenderFrameTransaction&&) noexcept = default;
auto RenderFrameTransaction::operator=(RenderFrameTransaction&&) noexcept
    -> RenderFrameTransaction& = default;

auto RenderFrameTransaction::Run() -> Result<FrameOutcome> {
    if (impl_ == nullptr) {
        return Result<FrameOutcome>::Err(ErrorCode::InvalidState,
                                         "Cannot run a moved-from render frame transaction",
                                         ErrorSubsystem::Application);
    }
    auto result = impl_->Run();
    if (result.IsOk() && impl_->frameTiming && impl_->frameResource &&
        impl_->phase == Impl::Phase::Retired) {
        impl_->frameTiming->frameSerial = impl_->frameResource->frameSerial;
    }
    return result;
}

} // namespace duct::app::product_render_runtime::detail
