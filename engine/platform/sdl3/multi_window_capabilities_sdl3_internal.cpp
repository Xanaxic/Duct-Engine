#include "engine/platform/sdl3/multi_window_capabilities_sdl3_internal.h"

namespace duct::platform::detail {

auto ResolveSdlMultiWindowCapabilities(std::string_view videoDriver) noexcept
    -> MultiWindowCapabilities {
    // Advertise only operations closed through the current public Platform/Window path. SDL or
    // native support by itself is insufficient.
    if (videoDriver == "windows") {
        return MultiWindowCapabilities{
            .topLevelWindows = true,
            .absoluteWindowPosition = true,
            .globalMousePosition = true,
            .hoveredWindowIdentity = true,
            .crossWindowPointerCapture = true,
            .relativePointerMode = true,
            .pointerInputPassthrough = true,
            .perWindowDpi = true,
            .utilityWindows = true,
            .parentWindows = true,
            .borderlessWindows = true,
        };
    }
    if (videoDriver == "x11") {
        return MultiWindowCapabilities{
            .topLevelWindows = true,
            .absoluteWindowPosition = true,
            .globalMousePosition = false,
            .hoveredWindowIdentity = false,
            .crossWindowPointerCapture = false,
            .relativePointerMode = false,
            .pointerInputPassthrough = false,
            .perWindowDpi = true,
            .utilityWindows = true,
            .parentWindows = true,
            .borderlessWindows = true,
        };
    }
    if (videoDriver == "wayland") {
        return MultiWindowCapabilities{
            .topLevelWindows = true,
            .absoluteWindowPosition = false,
            .globalMousePosition = false,
            .hoveredWindowIdentity = false,
            .crossWindowPointerCapture = false,
            .relativePointerMode = false,
            .pointerInputPassthrough = false,
            .perWindowDpi = true,
            .utilityWindows = false,
            .parentWindows = true,
            .borderlessWindows = true,
        };
    }
    return {};
}

} // namespace duct::platform::detail
