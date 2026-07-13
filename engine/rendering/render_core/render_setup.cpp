#include "render_setup.h"

#include "engine/core/error/error_code.h"

namespace duct::render {

auto ValidateRenderSetupDesc(const RenderSetupDesc& desc,
                             const std::vector<RenderCapability>& available)
    -> Result<RenderSetupValidationReport> {
    if (!IsValid(desc.pipelineId)) {
        return Result<RenderSetupValidationReport>::Err(
            ErrorCode::InvalidData, "RenderSetupDesc: pipelineId must be non-empty",
            duct::ErrorSubsystem::Rendering);
    }
    if (auto configResult = ValidateFramesInFlightConfig(desc.framesInFlight);
        configResult.IsErr()) {
        return Result<RenderSetupValidationReport>::Err(std::move(configResult).TakeError());
    }

    auto capabilityResult = NegotiateCapabilities(desc.capabilityRequest, available);
    if (capabilityResult.IsErr()) {
        return Result<RenderSetupValidationReport>::Err(std::move(capabilityResult).TakeError());
    }

    RenderSetupValidationReport report;
    report.capabilities = std::move(capabilityResult).Unwrap();
    if (auto outputResult = ValidateRenderOutputSet(desc.outputSet, &report.capabilities);
        outputResult.IsErr()) {
        return Result<RenderSetupValidationReport>::Err(std::move(outputResult).TakeError());
    }
    report.diagnostics = report.capabilities.diagnostics;
    return Result<RenderSetupValidationReport>::Ok(std::move(report));
}

} // namespace duct::render
