#pragma once

#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/render_core/render_output_surface.h"

#include <cstdint>
#include <string>
#include <vector>

namespace duct::render {

enum class RenderFrameKind : std::uint8_t {
    Scene,
    UiOnly,
    SceneWithUiComposite,
    OffscreenCapture,
};

enum class RenderFrameParticipant : std::uint8_t {
    UiLayoutPhase,
    SceneViewportPhase,
    UiDrawPhase,
    ScenePhase,
    CapturePhase,
};

struct FramePacingPolicy {
    std::uint32_t maxQueuedPresents = 1;
    bool ownsInterpolationAlpha = true;
};

struct FramesInFlightConfig {
    std::uint32_t maxFramesInFlight = 2;
    std::uint32_t cpuSubmitLead = 1;
};

enum class FrameBackPressurePolicy : std::uint8_t {
    RejectWhenUnsafe,
    WaitForRetirement,
};

enum class OwnerThreadAccessPolicy : std::uint8_t {
    SingleOwnerThread,
    ExplicitRenderThread,
};

struct OwnerThreadToken {
    std::uint64_t ownerId = 0;
};

struct RenderFrameBeginDesc {
    RenderFrameKind kind = RenderFrameKind::Scene;
    OwnerThreadToken ownerToken{};
    RenderOutputSetDesc outputSet;
};

enum class RenderFrameAbortReason : std::uint8_t {
    ValidationFailed,
    DeviceLost,
    ResizeRequired,
    Shutdown,
};

struct RenderFrameSnapshot {
    RenderFrameKind kind = RenderFrameKind::Scene;
    RenderFrameSerial serial{};
    RenderOutputSetDesc outputSet{};
    std::vector<RenderFrameParticipant> participants{};
    double frameTimeSeconds = 0.0;
    double interpolationAlpha = 0.0;
    std::string sceneSnapshotLabel{};
    std::string renderSettingsLabel{};
    bool debugEnabled = false;
};

[[nodiscard]] auto ValidateFramesInFlightConfig(const FramesInFlightConfig& config) -> Result<void>;

[[nodiscard]] auto BuildFrameParticipantOrder(RenderFrameKind kind)
    -> Result<std::vector<RenderFrameParticipant>>;

[[nodiscard]] auto CreateRenderFrameSnapshot(RenderFrameKind kind, RenderFrameSerial serial,
                                             const RenderOutputSetDesc& outputSet,
                                             double frameTimeSeconds, double interpolationAlpha)
    -> Result<RenderFrameSnapshot>;

} // namespace duct::render
