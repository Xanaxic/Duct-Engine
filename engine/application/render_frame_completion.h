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
};

struct FrameNoDevice {};

using FrameOutcome =
    std::variant<FramePresented, FrameNotPresented, FrameNoDevice>;

} // namespace duct::app
