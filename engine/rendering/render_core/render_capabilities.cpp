#include "render_capabilities.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <string>

namespace duct::render {

namespace {

[[nodiscard]] auto Contains(const std::vector<Capability>& capabilities,
                            Capability capability) -> bool {
    return std::find(capabilities.begin(), capabilities.end(), capability) != capabilities.end();
}

void AddUnique(std::vector<Capability>& capabilities, Capability capability) {
    if (!Contains(capabilities, capability)) {
        capabilities.push_back(capability);
    }
}

} // namespace

auto CapabilityName(Capability capability) noexcept -> const char* {
    switch (capability) {
    case Capability::SwapchainOutput:
        return "SwapchainOutput";
    case Capability::ViewportTextureOutput:
        return "ViewportTextureOutput";
    case Capability::OffscreenOutput:
        return "OffscreenOutput";
    case Capability::CaptureOutput:
        return "CaptureOutput";
    case Capability::XRViewArrayOutput:
        return "XRViewArrayOutput";
    case Capability::Multiview:
        return "Multiview";
    case Capability::UiCompositeFrame:
        return "UiCompositeFrame";
    case Capability::FrameGraphBuild:
        return "FrameGraphBuild";
    }
    return "Unknown";
}

auto NegotiateCapabilities(const CapabilityRequest& request,
                           const std::vector<Capability>& available)
    -> Result<CapabilityReport> {
    CapabilityReport report;

    for (Capability capability : request.required) {
        if (Contains(available, capability)) {
            AddUnique(report.enabled, capability);
            continue;
        }

        report.missingRequired.push_back(capability);
        report.diagnostics.Add(DiagnosticSeverity::Error,
                               "render.required_capability_missing",
                               std::string("Required render capability is unavailable: ") +
                                   CapabilityName(capability));
    }

    for (Capability capability : request.optional) {
        if (Contains(available, capability)) {
            AddUnique(report.enabled, capability);
            continue;
        }

        report.downgradedOptional.push_back(capability);
        report.diagnostics.Add(
            DiagnosticSeverity::Warning, "render.optional_capability_downgraded",
            std::string("Optional render capability downgraded: ") + CapabilityName(capability));
    }

    if (!report.missingRequired.empty()) {
        return Result<CapabilityReport>::Err(
            ErrorCode::InvalidData,
            "Render capability negotiation failed: required capabilities are unavailable",
            duct::ErrorSubsystem::Rendering);
    }

    return Result<CapabilityReport>::Ok(std::move(report));
}

} // namespace duct::render
