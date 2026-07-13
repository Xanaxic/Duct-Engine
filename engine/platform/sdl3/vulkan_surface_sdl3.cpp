#include "engine/platform/vulkan_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/platform/window.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <cstdint>
#include <string>
#include <vector>

namespace duct::platform {

auto CreateVulkanSurface(VkInstance instance, const Window& window) -> Result<VkSurfaceKHR> {
    auto nativeHandle = window.GetNativeHandle();
    if (nativeHandle.IsErr()) {
        return Result<VkSurfaceKHR>::Err(std::move(nativeHandle).TakeError());
    }
    auto* sdlWindow = static_cast<SDL_Window*>(nativeHandle.Unwrap());

    VkSurfaceKHR surface = VK_NULL_HANDLE;
    if (!SDL_Vulkan_CreateSurface(sdlWindow, instance, nullptr, &surface)) {
        return Result<VkSurfaceKHR>::Err(ErrorCode::PlatformFailure,
                                         std::string("SDL_Vulkan_CreateSurface failed: ") +
                                             SDL_GetError(),
                                         duct::ErrorSubsystem::Platform);
    }

    return Result<VkSurfaceKHR>::Ok(surface);
}

auto GetRequiredVulkanInstanceExtensions(const Window& /*window*/) -> std::vector<const char*> {
    std::uint32_t count = 0;
    const char* const* extensions = SDL_Vulkan_GetInstanceExtensions(&count);

    std::vector<const char*> result;
    result.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        result.push_back(extensions[i]);
    }
    return result;
}

} // namespace duct::platform
