#include "render_setup.h"

#include "engine/core/error/error_code.h"

namespace duct::render {

auto ValidateRenderSetupDesc(const RenderSetupDesc& desc,
                             const std::vector<RenderCapability>& available)
    -> Result<RenderSetupValidationReport> {
    if (!IsValid(desc.pipelineId)) {
        return Result<RenderSetupValidationReport>::Err(
            ErrorCode::InvalidData, "RenderSetupDesc: pipelineId must be non-empty");
    }
    if (auto configResult = ValidateFramesInFlightConfig(desc.framesInFlight);
        configResult.IsErr()) {
        return Result<RenderSetupValidationReport>::Err(configResult.GetError(),
                                                        std::string(configResult.GetMessage()));
    }

    auto capabilityResult = NegotiateCapabilities(desc.capabilityRequest, available);
    if (capabilityResult.IsErr()) {
        return Result<RenderSetupValidationReport>::Err(capabilityResult.GetError(),
                                                        std::string(capabilityResult.GetMessage()));
    }

    RenderSetupValidationReport report;
    report.capabilities = std::move(capabilityResult).Unwrap();
    if (auto outputResult = ValidateRenderOutputSet(desc.outputSet, &report.capabilities);
        outputResult.IsErr()) {
        return Result<RenderSetupValidationReport>::Err(outputResult.GetError(),
                                                        std::string(outputResult.GetMessage()));
    }
    report.diagnostics = report.capabilities.diagnostics;
    return Result<RenderSetupValidationReport>::Ok(std::move(report));
}

} // namespace duct::render
