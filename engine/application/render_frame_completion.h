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

struct RenderFramePresented {
    FramebufferExtent presentedExtent{};
};

struct RenderFrameNotPresented {
    FrameNotPresentedReason reason =
        FrameNotPresentedReason::PresentationUnavailableBeforeSubmission;
};

struct RenderFrameNoDevice {};

using RenderFrameOutcome =
    std::variant<RenderFramePresented, RenderFrameNotPresented, RenderFrameNoDevice>;

} // namespace duct::app
