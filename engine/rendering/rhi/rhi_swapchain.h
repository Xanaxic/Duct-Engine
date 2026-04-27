#pragma once

#include "rhi_types.h"

#include <cstdint>

namespace duct {
namespace rhi {

// Abstract swapchain handle.
// Phase 0: minimal query-only interface.
class RHISwapchain {
public:
    virtual ~RHISwapchain() = default;

    [[nodiscard]] virtual std::uint32_t GetImageCount() const noexcept = 0;
    [[nodiscard]] virtual std::uint32_t GetWidth() const noexcept = 0;
    [[nodiscard]] virtual std::uint32_t GetHeight() const noexcept = 0;
    [[nodiscard]] virtual Format GetFormat() const noexcept = 0;
    [[nodiscard]] virtual PresentMode GetPresentMode() const noexcept = 0;
};

} // namespace rhi
} // namespace duct
