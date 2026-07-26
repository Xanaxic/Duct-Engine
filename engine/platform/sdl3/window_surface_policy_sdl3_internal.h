#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/platform.h"

#include <SDL3/SDL_properties.h>

namespace duct::platform::detail {

/// Applies the backend-neutral public window contract to an SDL window-property set.
/// NativeHandleOnly leaves Vulkan capability absent; VulkanSurface declares it explicitly.
[[nodiscard]] auto ApplySdlWindowSurfaceIntent(SDL_PropertiesID properties,
                                               WindowSurfaceIntent intent) -> Result<void>;

} // namespace duct::platform::detail
