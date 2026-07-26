#include "engine/platform/sdl3/window_surface_policy_sdl3_internal.h"

#include "engine/core/error/error_code.h"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_video.h>

#include <string>

namespace duct::platform::detail {

auto ApplySdlWindowSurfaceIntent(SDL_PropertiesID properties, WindowSurfaceIntent intent)
    -> Result<void> {
    if (properties == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "SDL properties must be valid",
                                 duct::ErrorSubsystem::Platform);
    }

    switch (intent) {
    case WindowSurfaceIntent::NativeHandleOnly:
        return Result<void>::Ok();
    case WindowSurfaceIntent::VulkanSurface:
        if (!SDL_SetBooleanProperty(properties, SDL_PROP_WINDOW_CREATE_VULKAN_BOOLEAN, true)) {
            return Result<void>::Err(ErrorCode::PlatformFailure,
                                     std::string("SDL window Vulkan surface property failed: ") +
                                         SDL_GetError(),
                                     duct::ErrorSubsystem::Platform);
        }
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidData, "Unknown window surface intent",
                             duct::ErrorSubsystem::Platform);
}

} // namespace duct::platform::detail
