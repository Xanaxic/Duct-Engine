#include "render_setup.h"

#include "engine/core/error/error_code.h"

namespace duct::render {

auto ValidateSetupDesc(const SetupDesc& desc, const std::vector<Capability>& available)
    -> Result<SetupValidationReport> {
    if (!IsValid(desc.pipelineId)) {
        return Result<SetupValidationReport>::Err(ErrorCode::InvalidData,
                                                  "RenderSetupDesc: pipelineId must be non-empty",
                                                  duct::ErrorSubsystem::Rendering);
    }
    if (auto configResult = ValidateFramesInFlightConfig(desc.framesInFlight);
        configResult.IsErr()) {
        return Result<SetupValidationReport>::Err(std::move(configResult).TakeError());
    }

    auto capabilityResult = NegotiateCapabilities(desc.capabilityRequest, available);
    if (capabilityResult.IsErr()) {
        return Result<SetupValidationReport>::Err(std::move(capabilityResult).TakeError());
    }

    SetupValidationReport report;
    report.capabilities = std::move(capabilityResult).Unwrap();
    if (auto outputResult = ValidateOutputSet(desc.outputSet, &report.capabilities);
        outputResult.IsErr()) {
        return Result<SetupValidationReport>::Err(std::move(outputResult).TakeError());
    }
    report.diagnostics = report.capabilities.diagnostics;
    return Result<SetupValidationReport>::Ok(std::move(report));
}

} // namespace duct::render
