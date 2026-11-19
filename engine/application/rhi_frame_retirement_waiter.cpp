#include "rhi_frame_retirement_waiter.h"

#include "engine/core/error/error_code.h"
#include "engine/core/profiler/profiler.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <string>

namespace duct::app {

void RhiFrameRetirementWaiter::SetDevice(rhi::Device* device) noexcept {
    device_ = device;
}

auto RhiFrameRetirementWaiter::TrackSubmittedFrame(render::FrameSerial serial,
                                                   FrameResourceContext context) -> Result<void> {
    if (serial.value == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RHI frame retirement cannot track an invalid frame serial",
                                 duct::ErrorSubsystem::Application);
    }
    if (context.framesInFlight == 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RHI frame retirement cannot track a context with zero framesInFlight",
            duct::ErrorSubsystem::Application);
    }
    if (context.frameSlot >= context.framesInFlight) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RHI frame retirement cannot track a frame slot outside framesInFlight",
            duct::ErrorSubsystem::Application);
    }
    for (const auto& pending : pendingFrames_) {
        if (pending.serial.value == serial.value) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "RHI frame retirement already tracks lifecycle serial " +
                                         std::to_string(serial.value),
                                     duct::ErrorSubsystem::Application);
        }
    }

    pendingFrames_.push_back(PendingFrame{.serial = serial, .context = context});
    return Result<void>::Ok();
}

auto RhiFrameRetirementWaiter::WaitForFrameRetirement(render::FrameSerial serial) -> Result<void> {
    if (device_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RHI frame retirement requires an RHI device",
                                 duct::ErrorSubsystem::Application);
    }
    for (auto it = pendingFrames_.begin(); it != pendingFrames_.end(); ++it) {
        if (it->serial.value != serial.value) {
            continue;
        }

        DUCT_PROFILE_SCOPE("Wait for render frame retirement", profiler::Owner::Scene);
        auto waitResult = device_->WaitForFrameCompletion(rhi::FrameResourceContext{
            .frameSlot = it->context.frameSlot,
            .framesInFlight = it->context.framesInFlight,
            .frameSerial = it->context.frameSerial,
        });
        if (waitResult.IsErr()) {
            return duct::PropagateError(std::move(waitResult).TakeError(),
                                        "RHI frame retirement wait failed");
        }
        pendingFrames_.erase(it);
        return Result<void>::Ok();
    }

    return Result<void>::Err(ErrorCode::InvalidData,
                             "RHI frame retirement has no tracked RHI context for lifecycle "
                             "serial " +
                                 std::to_string(serial.value),
                             duct::ErrorSubsystem::Application);
}

void RhiFrameRetirementWaiter::Reset() noexcept {
    pendingFrames_.clear();
    device_ = nullptr;
}

} // namespace duct::app
