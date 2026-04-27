#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cassert>
#include <cmath>
#include <string_view>

namespace {

void TestClearColorDefaults() {
    const duct::rhi::ClearColor c;
    assert(std::fabs(c.r - 0.05f) < 0.001f);
    assert(std::fabs(c.g - 0.08f) < 0.001f);
    assert(std::fabs(c.b - 0.12f) < 0.001f);
    assert(std::fabs(c.a - 1.0f) < 0.001f);
}

void TestClearColorCustom() {
    const duct::rhi::ClearColor c{0.2f, 0.4f, 0.6f, 0.8f};
    assert(std::fabs(c.r - 0.2f) < 0.001f);
    assert(std::fabs(c.g - 0.4f) < 0.001f);
    assert(std::fabs(c.b - 0.6f) < 0.001f);
    assert(std::fabs(c.a - 0.8f) < 0.001f);
}

void TestRHIConfigDefaults() {
    const duct::rhi::RHIConfig cfg;
    assert(cfg.enableValidation);
    assert(cfg.enableDebugLabels);
    assert(cfg.maxFramesInFlight == 2);
    assert(cfg.preferredPresentMode == duct::rhi::PresentMode::Mailbox);
}

void TestRHIConfigCustom() {
    const duct::rhi::RHIConfig cfg{false, false, 3, duct::rhi::PresentMode::Immediate};
    assert(!cfg.enableValidation);
    assert(!cfg.enableDebugLabels);
    assert(cfg.maxFramesInFlight == 3);
    assert(cfg.preferredPresentMode == duct::rhi::PresentMode::Immediate);
}

void TestBackendEnum() {
    assert(static_cast<int>(duct::rhi::Backend::Vulkan) == 0);
}

void TestFormatEnum() {
    using duct::rhi::Format;
    assert(static_cast<int>(Format::Undefined) == 0);
    assert(static_cast<int>(Format::B8G8R8A8_UNorm) == 1);
    assert(static_cast<int>(Format::R8G8B8A8_UNorm) == 2);
    assert(static_cast<int>(Format::B8G8R8A8_SRGB) == 3);
    assert(static_cast<int>(Format::R8G8B8A8_SRGB) == 4);
}

void TestPresentModeEnum() {
    using duct::rhi::PresentMode;
    assert(static_cast<int>(PresentMode::Immediate) == 0);
    assert(static_cast<int>(PresentMode::Fifo) == 1);
    assert(static_cast<int>(PresentMode::Mailbox) == 2);
}

void TestBackendName() {
    const std::string_view name{duct::rhi::BackendName()};
    assert(name == "Vulkan");
}

} // namespace

int main() {
    TestClearColorDefaults();
    TestClearColorCustom();
    TestRHIConfigDefaults();
    TestRHIConfigCustom();
    TestBackendEnum();
    TestFormatEnum();
    TestPresentModeEnum();
    TestBackendName();
    return 0;
}
