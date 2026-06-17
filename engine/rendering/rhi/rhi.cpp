#include "rhi_device.h"

namespace duct::rhi {

const char* BackendName(Backend backend) noexcept {
    switch (backend) {
    case Backend::Vulkan:
        return "Vulkan";
    case Backend::D3D12:
        return "D3D12";
    }
    return "Unknown";
}

} // namespace duct::rhi
