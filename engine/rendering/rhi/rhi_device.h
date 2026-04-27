#pragma once

#include "rhi_command_list.h"
#include "rhi_config.h"
#include "rhi_types.h"

#include "engine/core/error/result.h"

#include <cstdint>
#include <memory>

namespace duct {
namespace platform {
class Window;
} // namespace platform
namespace rhi {

enum class Backend : std::uint8_t {
    Vulkan,
};

class RHISwapchain;

class RHIDevice {
public:
    virtual ~RHIDevice() = default;

    [[nodiscard]] virtual Backend GetBackend() const noexcept = 0;

    // Begin a new frame — acquire the next swapchain image.
    virtual auto BeginFrame() -> Result<void> = 0;

    // Phase 0 temporary clear path. Phase 1 replaces this with Frame Graph execution.
    virtual auto ClearAndPresent(const ClearColor& color) -> Result<void> = 0;

    // Wait for all GPU work to complete.
    virtual void WaitIdle() noexcept = 0;

    // Notify the device that the framebuffer has been resized.
    // Triggers swapchain recreation on next frame.
    virtual void OnFramebufferResize(std::uint32_t width, std::uint32_t height) = 0;

    // Access the swapchain (for querying properties).
    [[nodiscard]] virtual const RHISwapchain* GetSwapchain() const noexcept = 0;

    // Create a command list for the current frame.
    // The command list borrows the current frame's command buffer.
    // Only valid for the current frame — must not be stored across frames.
    [[nodiscard]] virtual auto BeginCommandList() -> Result<RHICommandList*> = 0;
};

// Factory — creates a platform-appropriate device.
// The Window reference provides the native surface handle.
auto CreateRHIDevice(const RHIConfig& config, const platform::Window& window)
    -> Result<std::unique_ptr<RHIDevice>>;

[[nodiscard]] const char* BackendName() noexcept;

} // namespace rhi
} // namespace duct
