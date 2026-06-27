#pragma once

#include "engine/rendering/render_core/render_capabilities.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/render_core/render_output_surface.h"
#include "engine/rendering/render_core/render_runtime_contract.h"

#include <string>

namespace duct::render {

struct RenderSetupDesc {
    RenderPipelineId pipelineId;
    RenderOutputSetDesc outputSet;
    RenderCapabilityRequest capabilityRequest;
    FramesInFlightConfig framesInFlight;
    FrameBackPressurePolicy backPressurePolicy = FrameBackPressurePolicy::RejectWhenUnsafe;
    OwnerThreadAccessPolicy ownerThreadPolicy = OwnerThreadAccessPolicy::SingleOwnerThread;
    FramePacingPolicy pacing;
    std::string setupName;
};

struct RenderSetupValidationReport {
    RenderCapabilityReport capabilities;
    RenderDiagnostics diagnostics;
};

[[nodiscard]] auto ValidateRenderSetupDesc(const RenderSetupDesc& desc,
                                           const std::vector<RenderCapability>& available)
    -> Result<RenderSetupValidationReport>;

} // namespace duct::render
