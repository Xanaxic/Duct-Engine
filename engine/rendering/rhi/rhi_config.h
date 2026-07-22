#pragma once

#include "rhi_types.h"

#include <cstdint>

namespace duct::rhi {

enum class Backend : std::uint8_t {
    Vulkan,
    D3D12,
};

struct RHIDescriptorHeapBudget {
    // Fixed shader-visible descriptor heap budgets for backends that expose this model.
    // Backends without fixed descriptor heaps must report unsupported diagnostics instead of
    // fabricating heap usage numbers.
    std::uint32_t viewDescriptors = 4096;
    std::uint32_t samplerDescriptors = 1024;
};

struct RHIConfig {
    // D3D12 validation is process-global and must remain identical across adapter enumeration and
    // device creation because both paths can perform native device probes.
    bool enableValidation = true;
    bool enableDebugLabels = true;
    std::uint32_t maxFramesInFlight = 2;
    PresentMode preferredPresentMode = PresentMode::Mailbox;
    Backend preferredBackend = Backend::Vulkan;
    bool requireSwapchainTransferSrc = false;
    RHIDescriptorHeapBudget descriptorHeapBudget{};
};

} // namespace duct::rhi
