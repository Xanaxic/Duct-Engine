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
    if (desc.context.frameSerial == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 owner + " RHI frame resource context has an invalid serial",
                                 duct::ErrorSubsystem::Application);
    }
    // Lifecycle serials count every product-frame attempt, while RHI serials count only active
    // device frames. PresentationBatchInactive intentionally advances neither the RHI serial nor
    // its slot, so the two serial domains may diverge and are mapped explicitly by the retirement
    // waiter after a submitted frame.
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
