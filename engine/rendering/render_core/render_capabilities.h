#pragma once

#include "engine/rendering/render_core/render_diagnostics.h"

#include <cstdint>
#include <string>
#include <vector>

namespace duct::render {

enum class Capability : std::uint16_t {
    SwapchainOutput,
    ViewportTextureOutput,
    OffscreenOutput,
    CaptureOutput,
    XRViewArrayOutput,
    Multiview,
    UiCompositeFrame,
    FrameGraphBuild,
};

struct CapabilityRequest {
    std::vector<Capability> required;
    std::vector<Capability> optional;
};

struct CapabilityReport {
    std::vector<Capability> enabled;
    std::vector<Capability> missingRequired;
    std::vector<Capability> downgradedOptional;
    Diagnostics diagnostics;

    [[nodiscard]] auto Supports(Capability capability) const -> bool {
        for (Capability enabledCapability : enabled) {
            if (enabledCapability == capability) {
                return true;
            }
        }
        return false;
    }
};

[[nodiscard]] auto CapabilityName(Capability capability) noexcept -> const char*;

[[nodiscard]] auto NegotiateCapabilities(const CapabilityRequest& request,
                                         const std::vector<Capability>& available)
    -> Result<CapabilityReport>;

} // namespace duct::render
