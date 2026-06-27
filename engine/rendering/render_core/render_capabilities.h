#pragma once

#include "engine/rendering/render_core/render_diagnostics.h"

#include <cstdint>
#include <string>
#include <vector>

namespace duct::render {

enum class RenderCapability : std::uint16_t {
    SwapchainOutput,
    ViewportTextureOutput,
    OffscreenOutput,
    CaptureOutput,
    XRViewArrayOutput,
    Multiview,
    UiCompositeFrame,
    FrameGraphBuild,
};

struct RenderCapabilityRequest {
    std::vector<RenderCapability> required;
    std::vector<RenderCapability> optional;
};

struct RenderCapabilityReport {
    std::vector<RenderCapability> enabled;
    std::vector<RenderCapability> missingRequired;
    std::vector<RenderCapability> downgradedOptional;
    RenderDiagnostics diagnostics;

    [[nodiscard]] auto Supports(RenderCapability capability) const -> bool {
        for (RenderCapability enabledCapability : enabled) {
            if (enabledCapability == capability) {
                return true;
            }
        }
        return false;
    }
};

[[nodiscard]] auto CapabilityName(RenderCapability capability) noexcept -> const char*;

[[nodiscard]] auto NegotiateCapabilities(const RenderCapabilityRequest& request,
                                         const std::vector<RenderCapability>& available)
    -> Result<RenderCapabilityReport>;

} // namespace duct::render
