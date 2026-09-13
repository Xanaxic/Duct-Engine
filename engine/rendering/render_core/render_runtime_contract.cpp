#include "render_runtime_contract.h"

#include "engine/core/error/error_code.h"

namespace duct::render {

auto ValidateFramesInFlightConfig(const FramesInFlightConfig& config) -> Result<void> {
    if (config.maxFramesInFlight == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FramesInFlightConfig: maxFramesInFlight must be > 0",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (config.cpuSubmitLead == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FramesInFlightConfig: cpuSubmitLead must be > 0",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (config.cpuSubmitLead > config.maxFramesInFlight) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FramesInFlightConfig: cpuSubmitLead must be <= maxFramesInFlight",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto BuildFrameParticipantOrder(FrameKind kind) -> Result<std::vector<FrameParticipant>> {
    switch (kind) {
    case FrameKind::Scene:
        return Result<std::vector<FrameParticipant>>::Ok({FrameParticipant::ScenePhase});
    case FrameKind::UiOnly:
        return Result<std::vector<FrameParticipant>>::Ok({FrameParticipant::UiDrawPhase});
    case FrameKind::SceneWithUiComposite:
        return Result<std::vector<FrameParticipant>>::Ok({FrameParticipant::UiLayoutPhase,
                                                          FrameParticipant::SceneViewportPhase,
                                                          FrameParticipant::UiDrawPhase});
    case FrameKind::OffscreenCapture:
        return Result<std::vector<FrameParticipant>>::Ok(
            {FrameParticipant::ScenePhase, FrameParticipant::CapturePhase});
    }
    return Result<std::vector<FrameParticipant>>::Err(
        ErrorCode::InvalidData, "Unknown RenderFrameKind", duct::ErrorSubsystem::Rendering);
}

auto CreateFrameSnapshot(FrameKind kind, FrameSerial serial, const OutputSetDesc& outputSet,
                         double frameTimeSeconds, double interpolationAlpha)
    -> Result<FrameSnapshot> {
    auto order = BuildFrameParticipantOrder(kind);
    if (order.IsErr()) {
        return Result<FrameSnapshot>::Err(std::move(order).TakeError());
    }
    if (auto outputResult = ValidateOutputSet(outputSet, nullptr); outputResult.IsErr()) {
        return Result<FrameSnapshot>::Err(std::move(outputResult).TakeError());
    }

    FrameSnapshot snapshot;
    snapshot.kind = kind;
    snapshot.serial = serial;
    snapshot.outputSet = outputSet;
    snapshot.participants = std::move(order).Unwrap();
    snapshot.frameTimeSeconds = frameTimeSeconds;
    snapshot.interpolationAlpha = interpolationAlpha;
    return Result<FrameSnapshot>::Ok(std::move(snapshot));
}

} // namespace duct::render
