#pragma once

#include <cstdint>

namespace duct {
namespace rhi {

enum class Backend : std::uint8_t {
    Vulkan,
};

class RHIDevice {
public:
    virtual ~RHIDevice() = default;

    [[nodiscard]] virtual Backend GetBackend() const noexcept = 0;
};

[[nodiscard]] const char* BackendName() noexcept;

} // namespace rhi
} // namespace duct
