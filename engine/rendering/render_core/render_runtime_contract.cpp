#include "render_runtime_contract.h"

#include "engine/core/error/error_code.h"

namespace duct::render {

auto ValidateFramesInFlightConfig(const FramesInFlightConfig& config) -> Result<void> {
    if (config.maxFramesInFlight == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FramesInFlightConfig: maxFramesInFlight must be > 0");
    }
    if (config.cpuSubmitLead == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "FramesInFlightConfig: cpuSubmitLead must be > 0");
    }
    if (config.cpuSubmitLead > config.maxFramesInFlight) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "FramesInFlightConfig: cpuSubmitLead must be <= maxFramesInFlight");
    }
    return Result<void>::Ok();
}

auto BuildFrameParticipantOrder(RenderFrameKind kind)
    -> Result<std::vector<RenderFrameParticipant>> {
    switch (kind) {
    case RenderFrameKind::Scene:
        return Result<std::vector<RenderFrameParticipant>>::Ok(
            {RenderFrameParticipant::ScenePhase});
    case RenderFrameKind::UiOnly:
        return Result<std::vector<RenderFrameParticipant>>::Ok(
            {RenderFrameParticipant::UiDrawPhase});
    case RenderFrameKind::SceneWithUiComposite:
        return Result<std::vector<RenderFrameParticipant>>::Ok(
            {RenderFrameParticipant::UiLayoutPhase, RenderFrameParticipant::SceneViewportPhase,
             RenderFrameParticipant::UiDrawPhase});
    case RenderFrameKind::OffscreenCapture:
        return Result<std::vector<RenderFrameParticipant>>::Ok(
            {RenderFrameParticipant::ScenePhase, RenderFrameParticipant::CapturePhase});
    }
    return Result<std::vector<RenderFrameParticipant>>::Err(ErrorCode::InvalidData,
                                                            "Unknown RenderFrameKind");
}

auto CreateRenderFrameSnapshot(RenderFrameKind kind, RenderFrameSerial serial,
                               const RenderOutputSetDesc& outputSet, double frameTimeSeconds,
                               double interpolationAlpha) -> Result<RenderFrameSnapshot> {
    auto order = BuildFrameParticipantOrder(kind);
    if (order.IsErr()) {
        return Result<RenderFrameSnapshot>::Err(order.GetError(), std::string(order.GetMessage()));
    }
    if (auto outputResult = ValidateRenderOutputSet(outputSet, nullptr); outputResult.IsErr()) {
        return Result<RenderFrameSnapshot>::Err(outputResult.GetError(),
                                                std::string(outputResult.GetMessage()));
    }

    RenderFrameSnapshot snapshot;
    snapshot.kind = kind;
    snapshot.serial = serial;
    snapshot.outputSet = outputSet;
    snapshot.participants = std::move(order).Unwrap();
    snapshot.frameTimeSeconds = frameTimeSeconds;
    snapshot.interpolationAlpha = interpolationAlpha;
    return Result<RenderFrameSnapshot>::Ok(std::move(snapshot));
}

} // namespace duct::render
