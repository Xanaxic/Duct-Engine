#include "d3d12_window.h"

#include <SDL3/SDL.h>

#include <string>

namespace duct::rhi::d3d12 {

auto GetWin32Hwnd(const platform::Window& window) -> Result<HWND> {
    auto nativeHandle = window.GetNativeHandle();
    if (nativeHandle.IsErr()) {
        return Result<HWND>::Err(std::move(nativeHandle).TakeError());
    }

    auto* sdlWindow = static_cast<SDL_Window*>(nativeHandle.Unwrap());
    if (sdlWindow == nullptr) {
        return Result<HWND>::Err(ErrorCode::NotInitialized,
                                 "D3D12 requires an initialized SDL window",
                                 duct::ErrorSubsystem::Rendering);
    }

    const SDL_PropertiesID properties = SDL_GetWindowProperties(sdlWindow);
    if (properties == 0) {
        return Result<HWND>::Err(ErrorCode::InvalidData,
                                 std::string("SDL_GetWindowProperties failed: ") + SDL_GetError(),
                                 duct::ErrorSubsystem::Rendering);
    }

    void* hwnd = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
    if (hwnd == nullptr) {
        return Result<HWND>::Err(ErrorCode::InvalidData,
                                 "D3D12 requires a Win32 HWND from SDL window properties",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<HWND>::Ok(static_cast<HWND>(hwnd));
}

} // namespace duct::rhi::d3d12
