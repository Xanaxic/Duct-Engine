#pragma once

#include "engine/core/error/result.h"
#include "event.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace duct {
namespace platform {

class Window;
struct Event;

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

struct PlatformInitDesc {
    const char* appName = "Duct Engine";
    bool enableGamepad = false;
};

class Platform {
public:
    static auto Create(const PlatformInitDesc& desc) -> Result<Platform>;

    Platform() noexcept = default;
    Platform(Platform&& other) noexcept;
    auto operator=(Platform&& other) noexcept -> Platform&;
    ~Platform();

    Platform(const Platform&) = delete;
    auto operator=(const Platform&) -> Platform& = delete;

    auto CreateWindow(const WindowDesc& desc) -> Result<Window>;
    void PollEvents();
    bool ShouldQuit() const noexcept;

    // Returns the events accumulated during the last PollEvents() call.
    [[nodiscard]] const std::vector<Event>& GetEvents() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;

    explicit Platform(std::unique_ptr<Impl> impl);
};

[[nodiscard]] const char* BackendName() noexcept;

} // namespace platform
} // namespace duct
