#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <span>
#include <utility>
#include <variant>

namespace duct::tests::rendering {

namespace detail {

[[nodiscard]] inline auto
MakeUnavailablePresentationError(duct::rhi::PresentationUnavailableReason reason) -> duct::Error {
    switch (reason) {
    case duct::rhi::PresentationUnavailableReason::ZeroExtent:
        return duct::Error(duct::ErrorCode::InvalidState,
                           "Presentation target has zero drawable extent",
                           duct::ErrorSubsystem::Rendering);
    case duct::rhi::PresentationUnavailableReason::NotReady:
        return duct::Error(duct::ErrorCode::InvalidState, "Presentation target is not ready",
                           duct::ErrorSubsystem::Rendering);
    case duct::rhi::PresentationUnavailableReason::OutOfDate:
        return duct::Error(duct::ErrorCode::SwapchainOutOfDate,
                           "Presentation target is out of date", duct::ErrorSubsystem::Rendering);
    case duct::rhi::PresentationUnavailableReason::Occluded:
        return duct::Error(duct::ErrorCode::InvalidState, "Presentation target is occluded",
                           duct::ErrorSubsystem::Rendering);
    case duct::rhi::PresentationUnavailableReason::SurfaceLost:
        return duct::Error(duct::ErrorCode::BackendFailure, "Presentation target surface is lost",
                           duct::ErrorSubsystem::Rendering);
    }

    return duct::Error(duct::ErrorCode::InvalidData,
                       "Presentation target reported an unknown unavailable reason",
                       duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] inline auto MakeNotPresentedError(duct::rhi::NotPresentedReason reason)
    -> duct::Error {
    switch (reason) {
    case duct::rhi::NotPresentedReason::OutOfDate:
        return duct::Error(duct::ErrorCode::SwapchainOutOfDate,
                           "Submitted presentation target became out of date",
                           duct::ErrorSubsystem::Rendering);
    case duct::rhi::NotPresentedReason::Occluded:
        return duct::Error(duct::ErrorCode::InvalidState,
                           "Submitted presentation target was occluded",
                           duct::ErrorSubsystem::Rendering);
    case duct::rhi::NotPresentedReason::SurfaceLost:
        return duct::Error(duct::ErrorCode::BackendFailure,
                           "Submitted presentation target surface was lost",
                           duct::ErrorSubsystem::Rendering);
    case duct::rhi::NotPresentedReason::StillDrawing:
        return duct::Error(duct::ErrorCode::InvalidState,
                           "Submitted presentation target was still drawing",
                           duct::ErrorSubsystem::Rendering);
    }

    return duct::Error(duct::ErrorCode::InvalidData,
                       "Submitted presentation target reported an unknown outcome",
                       duct::ErrorSubsystem::Rendering);
}

struct ConsumeTargetSubmitOutcome final {
    [[nodiscard]] auto operator()(duct::rhi::PresentedTarget&&) const -> duct::Result<void> {
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] auto operator()(duct::rhi::NotPresentedTarget&& target) const
        -> duct::Result<void> {
        return duct::Result<void>::Err(MakeNotPresentedError(target.reason));
    }

    [[nodiscard]] auto operator()(duct::rhi::FailedPresentationTarget&& target) const
        -> duct::Result<void> {
        return duct::Result<void>::Err(std::move(target.failure));
    }
};

} // namespace detail

[[nodiscard]] inline auto BeginPresentationFrame(duct::rhi::RHIDevice& device,
                                                 duct::rhi::PresentationTargetHandle target)
    -> duct::Result<duct::rhi::PresentationBatchActive> {
    const duct::rhi::PresentationTargetRequest request{.target = target};
    auto begin = device.BeginPresentationBatch(std::span{&request, 1U});
    if (begin.IsErr()) {
        return duct::Result<duct::rhi::PresentationBatchActive>::Err(std::move(begin).TakeError());
    }

    auto outcome = std::move(begin).Unwrap();
    if (auto* active = std::get_if<duct::rhi::PresentationBatchActive>(&outcome)) {
        if (active->acquired.size() != 1U || active->acquired.front().target != target ||
            !active->unavailable.empty() || !active->failed.empty()) {
            auto failure = duct::Error(
                duct::ErrorCode::InvalidData,
                "Single-target presentation begin returned an inconsistent active outcome",
                duct::ErrorSubsystem::Rendering);
            auto abort = device.AbortPresentationBatch(std::move(active->batch));
            if (abort.IsErr()) {
                failure = std::move(failure).WithRelated(std::move(abort).TakeError().WithContext(
                    "aborting inconsistent single-target presentation batch"));
            }
            return duct::Result<duct::rhi::PresentationBatchActive>::Err(std::move(failure));
        }
        return duct::Result<duct::rhi::PresentationBatchActive>::Ok(std::move(*active));
    }

    auto inactive = std::get<duct::rhi::PresentationBatchInactive>(std::move(outcome));
    if (inactive.failed.size() == 1U && inactive.unavailable.empty() &&
        inactive.failed.front().target == target) {
        return duct::Result<duct::rhi::PresentationBatchActive>::Err(
            std::move(inactive.failed.front().failure));
    }
    if (inactive.unavailable.size() == 1U && inactive.failed.empty() &&
        inactive.unavailable.front().target == target) {
        return duct::Result<duct::rhi::PresentationBatchActive>::Err(
            detail::MakeUnavailablePresentationError(inactive.unavailable.front().reason));
    }
    return duct::Result<duct::rhi::PresentationBatchActive>::Err(
        duct::ErrorCode::InvalidData,
        "Single-target presentation begin returned an inconsistent inactive outcome",
        duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] inline auto
ConsumeSubmitAndPresentOutcome(duct::Result<duct::rhi::SubmitPresentationBatchOutcome>&& submitted)
    -> duct::Result<void> {
    if (submitted.IsErr()) {
        return duct::Result<void>::Err(std::move(submitted).TakeError());
    }

    auto outcome = std::move(submitted).Unwrap();
    if (auto* untrackable = std::get_if<duct::rhi::RhiUntrackableSubmission>(&outcome)) {
        return duct::Result<void>::Err(std::move(*untrackable).TakeError());
    }

    auto tracked = std::get<duct::rhi::SubmittedPresentationBatch>(std::move(outcome));
    for (auto& targetOutcome : std::move(tracked).TakeTargetOutcomes()) {
        auto consumed = std::visit(detail::ConsumeTargetSubmitOutcome{}, std::move(targetOutcome));
        if (consumed.IsErr()) {
            return duct::Result<void>::Err(std::move(consumed).TakeError());
        }
    }
    return duct::Result<void>::Ok();
}

[[nodiscard]] inline auto
SubmitActivePresentationClearFrame(duct::rhi::RHIDevice& device,
                                   duct::rhi::PresentationBatchActive&& active,
                                   const duct::rhi::ClearColor& color) -> duct::Result<void> {
    auto abortWith = [&device, &active](auto& result) -> duct::Result<void> {
        auto failure = std::move(result).TakeError();
        auto abort = device.AbortPresentationBatch(std::move(active.batch));
        if (abort.IsErr()) {
            return duct::PropagateError(std::move(abort).TakeError(),
                                        "Presentation clear frame abort failed");
        }
        return duct::Result<void>::Err(std::move(failure));
    };

    if (active.acquired.size() != 1U) {
        auto abort = device.AbortPresentationBatch(std::move(active.batch));
        if (abort.IsErr()) {
            return duct::PropagateError(std::move(abort).TakeError(),
                                        "Presentation clear frame abort failed");
        }
        return duct::Result<void>::Err(
            duct::ErrorCode::InvalidData,
            "Presentation clear frame requires exactly one acquired target",
            duct::ErrorSubsystem::Rendering);
    }
    const auto acquired = active.acquired.front();

    auto commandListResult = device.BeginCommandList();
    if (commandListResult.IsErr()) {
        return abortWith(commandListResult);
    }
    duct::rhi::RHICommandList* commandList = commandListResult.Unwrap();

    auto beginCommandList = commandList->Begin();
    if (beginCommandList.IsErr()) {
        return abortWith(beginCommandList);
    }

    duct::rhi::RenderingInfo renderingInfo{};
    renderingInfo.colorAttachment.target.kind =
        duct::rhi::RenderingAttachmentTargetKind::PresentationTarget;
    renderingInfo.colorAttachment.target.presentationTarget = acquired.target;
    renderingInfo.colorAttachment.format = acquired.info.colorFormat;
    renderingInfo.colorAttachment.clearColor = color;
    renderingInfo.colorAttachment.loadOp = duct::rhi::LoadOp::Clear;
    renderingInfo.colorAttachment.storeOp = duct::rhi::StoreOp::Store;
    renderingInfo.colorAttachment.finalState = duct::rhi::ResourceState::Present;
    renderingInfo.renderWidth = acquired.info.width;
    renderingInfo.renderHeight = acquired.info.height;

    auto beginRendering = commandList->BeginRendering(renderingInfo);
    if (beginRendering.IsErr()) {
        return abortWith(beginRendering);
    }

    auto endRendering = commandList->EndRendering();
    if (endRendering.IsErr()) {
        return abortWith(endRendering);
    }

    auto endCommandList = commandList->End();
    if (endCommandList.IsErr()) {
        return abortWith(endCommandList);
    }

    return ConsumeSubmitAndPresentOutcome(
        device.SubmitAndPresent(std::move(active.batch), *commandList));
}

[[nodiscard]] inline auto SubmitPresentationClearFrame(duct::rhi::RHIDevice& device,
                                                       duct::rhi::PresentationTargetHandle target,
                                                       const duct::rhi::ClearColor& color,
                                                       bool* frameStarted = nullptr)
    -> duct::Result<void> {
    if (frameStarted != nullptr) {
        *frameStarted = false;
    }
    auto begin = BeginPresentationFrame(device, target);
    if (begin.IsErr()) {
        return duct::Result<void>::Err(std::move(begin).TakeError());
    }
    auto active = std::move(begin).Unwrap();
    if (frameStarted != nullptr) {
        *frameStarted = true;
    }
    if (active.frame.framesInFlight == 0U) {
        auto abort = device.AbortPresentationBatch(std::move(active.batch));
        if (abort.IsErr()) {
            return duct::PropagateError(std::move(abort).TakeError(),
                                        "Invalid presentation frame abort failed");
        }
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Presentation clear frame reported zero frame slots",
                                       duct::ErrorSubsystem::Rendering);
    }

    return SubmitActivePresentationClearFrame(device, std::move(active), color);
}

} // namespace duct::tests::rendering
