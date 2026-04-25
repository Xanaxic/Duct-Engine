#include "engine/core/core.h"
#include "engine/platform/platform.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <iostream>

int main() {
    std::cout << "Duct Runtime " << duct::core::VersionString() << '\n';
    std::cout << "Platform backend: " << duct::platform::BackendName() << '\n';
    std::cout << "RHI backend: " << duct::rhi::BackendName() << '\n';
    return 0;
}
