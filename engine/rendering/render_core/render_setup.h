#pragma once

#include "engine/rendering/render_core/render_capabilities.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/render_core/render_output_surface.h"
#include "engine/rendering/render_core/render_runtime_contract.h"

#include <string>

namespace duct::render {

struct SetupDesc {
    PipelineId pipelineId;
    OutputSetDesc outputSet;
    CapabilityRequest capabilityRequest;
    FramesInFlightConfig framesInFlight;
    FrameBackPressurePolicy backPressurePolicy = FrameBackPressurePolicy::RejectWhenUnsafe;
    OwnerThreadAccessPolicy ownerThreadPolicy = OwnerThreadAccessPolicy::SingleOwnerThread;
    FramePacingPolicy pacing;
    std::string setupName;
};

struct SetupValidationReport {
    CapabilityReport capabilities;
    Diagnostics diagnostics;
};

[[nodiscard]] auto ValidateSetupDesc(const SetupDesc& desc,
                                           const std::vector<Capability>& available)
    -> Result<SetupValidationReport>;

} // namespace duct::render
