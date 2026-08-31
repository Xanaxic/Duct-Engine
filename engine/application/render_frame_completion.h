#pragma once

#include "engine/application/window_resize_coordinator.h"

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

struct RenderFrameNoRenderDevice {};

using RenderFrameCompletion =
    std::variant<RenderFramePresented, RenderFrameNotPresented, RenderFrameNoRenderDevice>;

} // namespace duct::app
