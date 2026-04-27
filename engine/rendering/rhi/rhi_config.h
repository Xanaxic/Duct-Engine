#pragma once

#include "rhi_types.h"

#include <cstdint>

namespace duct {
namespace rhi {

struct RHIConfig {
    bool enableValidation = true;
    bool enableDebugLabels = true;
    std::uint32_t maxFramesInFlight = 2;
    PresentMode preferredPresentMode = PresentMode::Mailbox;
};

} // namespace rhi
} // namespace duct
