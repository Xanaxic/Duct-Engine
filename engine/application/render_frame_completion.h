#pragma once

#include "engine/application/window_resize_coalescer.h"

#include <cstdint>
#include <variant>

namespace duct::app {

enum class FrameNotPresentedReason : std::uint8_t {
    RecoverableRenderPathFailure,
    PresentationUnavailableBeforeSubmission,
    PresentationOutOfDateAfterSubmission,
    PresentationOccludedAfterSubmission,
    PresentationSurfaceLost,
    PresentationStillDrawing,
};

struct FramePresented {
    FramebufferExtent presentedExtent{};
};

struct FrameNotPresented {
    FrameNotPresentedReason reason =
        FrameNotPresentedReason::PresentationUnavailableBeforeSubmission;
    // True when a non-primary presentation target (for example a supplemental tool window)
    // presented this frame even though the primary target did not. The game loop uses this to keep
    // pacing from presentation instead of sleeping. Only the submitted path assigns it; earlier
    // failures and inactive batches leave it false, which already means "nothing presented".
    bool supplementalPresented = false;
};

struct FrameNoDevice {};

using FrameOutcome = std::variant<FramePresented, FrameNotPresented, FrameNoDevice>;

} // namespace duct::app
