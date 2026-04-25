#pragma once

#include <cstdint>

namespace duct {
namespace platform {

enum class VsyncMode : std::uint8_t {
    Off,
    On,
    Mailbox,
    Adaptive,
};

struct WindowDesc {
    const char* title = "Duct Engine";
    std::uint32_t width = 1280;
    std::uint32_t height = 720;
    VsyncMode vsync = VsyncMode::Mailbox;
    bool resizable = true;
    bool highDpi = true;
};

[[nodiscard]] const char* BackendName() noexcept;

} // namespace platform
} // namespace duct
