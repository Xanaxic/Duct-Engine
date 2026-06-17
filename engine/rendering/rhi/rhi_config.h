#pragma once

#include "rhi_types.h"

#include <cstdint>

namespace duct::rhi {

enum class Backend : std::uint8_t {
    Vulkan,
    D3D12,
};

struct RHIConfig {
    bool enableValidation = true;
    bool enableDebugLabels = true;
    std::uint32_t maxFramesInFlight = 2;
    PresentMode preferredPresentMode = PresentMode::Mailbox;
    Backend preferredBackend = Backend::Vulkan;
};

} // namespace duct::rhi
