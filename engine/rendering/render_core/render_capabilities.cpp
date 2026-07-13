#include "render_capabilities.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <string>

namespace duct::render {

namespace {

[[nodiscard]] auto Contains(const std::vector<RenderCapability>& capabilities,
                            RenderCapability capability) -> bool {
    return std::find(capabilities.begin(), capabilities.end(), capability) != capabilities.end();
}

void AddUnique(std::vector<RenderCapability>& capabilities, RenderCapability capability) {
    if (!Contains(capabilities, capability)) {
        capabilities.push_back(capability);
    }
}

} // namespace

auto CapabilityName(RenderCapability capability) noexcept -> const char* {
    switch (capability) {
    case RenderCapability::SwapchainOutput:
        return "SwapchainOutput";
    case RenderCapability::ViewportTextureOutput:
        return "ViewportTextureOutput";
    case RenderCapability::OffscreenOutput:
        return "OffscreenOutput";
    case RenderCapability::CaptureOutput:
        return "CaptureOutput";
    case RenderCapability::XRViewArrayOutput:
        return "XRViewArrayOutput";
    case RenderCapability::Multiview:
        return "Multiview";
    case RenderCapability::UiCompositeFrame:
        return "UiCompositeFrame";
    case RenderCapability::FrameGraphBuild:
        return "FrameGraphBuild";
    }
    return "Unknown";
}

auto NegotiateCapabilities(const RenderCapabilityRequest& request,
                           const std::vector<RenderCapability>& available)
    -> Result<RenderCapabilityReport> {
    RenderCapabilityReport report;

    for (RenderCapability capability : request.required) {
        if (Contains(available, capability)) {
            AddUnique(report.enabled, capability);
            continue;
        }

        report.missingRequired.push_back(capability);
        report.diagnostics.Add(RenderDiagnosticSeverity::Error,
                               "render.required_capability_missing",
                               std::string("Required render capability is unavailable: ") +
                                   CapabilityName(capability));
    }

    for (RenderCapability capability : request.optional) {
        if (Contains(available, capability)) {
            AddUnique(report.enabled, capability);
            continue;
        }

        report.downgradedOptional.push_back(capability);
        report.diagnostics.Add(
            RenderDiagnosticSeverity::Warning, "render.optional_capability_downgraded",
            std::string("Optional render capability downgraded: ") + CapabilityName(capability));
    }

    if (!report.missingRequired.empty()) {
        return Result<RenderCapabilityReport>::Err(
            ErrorCode::InvalidData,
            "Render capability negotiation failed: required capabilities are unavailable",
            duct::ErrorSubsystem::Rendering);
    }

    return Result<RenderCapabilityReport>::Ok(std::move(report));
}

} // namespace duct::render
