#include "render_frame_resource_binding.h"

#include "engine/core/error/error_code.h"

#include <string>

namespace duct::app {

namespace {

[[nodiscard]] auto OwnerName(const RenderFrameResourceBindingDesc& desc) -> std::string {
    return desc.ownerName != nullptr ? std::string(desc.ownerName) : std::string("Render path");
}

} // namespace

auto ValidateRenderFrameResourceBinding(const RenderFrameResourceBindingDesc& desc)
    -> Result<void> {
    const auto owner = OwnerName(desc);
    if (desc.activeToken == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 owner + " frame resource context bound without active frame",
                                 duct::ErrorSubsystem::Application);
    }
    if (desc.expectedFramesInFlight == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 owner + " RenderSetup has zero framesInFlight",
                                 duct::ErrorSubsystem::Application);
    }
    if (desc.context.framesInFlight == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 owner + " frame resource context has zero framesInFlight",
                                 duct::ErrorSubsystem::Application);
    }
    if (desc.context.framesInFlight != desc.expectedFramesInFlight) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            owner + " frame resource context framesInFlight does not match RenderSetup",
            duct::ErrorSubsystem::Application);
    }
    auto frameSerial = desc.activeToken->GetFrameSerial();
    if (frameSerial.IsErr()) {
        return Result<void>::Err(std::move(frameSerial).TakeError());
    }
    if (desc.context.frameSerial != frameSerial.Unwrap().value) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 owner + " RHI frame serial does not match lifecycle token serial",
                                 duct::ErrorSubsystem::Application);
    }
    auto frameSlot = desc.activeToken->GetFrameSlot();
    if (frameSlot.IsErr()) {
        return Result<void>::Err(std::move(frameSlot).TakeError());
    }
    if (desc.context.frameSlot != frameSlot.Unwrap().value) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 owner + " RHI frame slot does not match lifecycle slot",
                                 duct::ErrorSubsystem::Application);
    }
    return Result<void>::Ok();
}

} // namespace duct::app
