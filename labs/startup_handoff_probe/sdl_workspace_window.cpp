#include "sdl_workspace_window.h"

#include "engine/core/error/error_code.h"

#include <SDL3/SDL_properties.h>

#include <algorithm>
#include <string>
#include <thread>
#include <utility>

namespace duct::startup_handoff_probe {

namespace {

[[nodiscard]] auto MakeSdlError(const char* operation) -> Error {
    return Error(ErrorCode::PlatformFailure, std::string(operation) + " failed: " + SDL_GetError(),
                 ErrorSubsystem::Platform);
}

[[nodiscard]] auto CheckedExtent(int width, int height, const char* operation)
    -> Result<PixelExtent> {
    if (width <= 0 || height <= 0) {
        return Result<PixelExtent>::Err(
            ErrorCode::InvalidState, std::string(operation) + " returned a zero or negative extent",
            ErrorSubsystem::Platform);
    }
    return Result<PixelExtent>::Ok(PixelExtent{.width = static_cast<std::uint32_t>(width),
                                               .height = static_cast<std::uint32_t>(height)});
}

} // namespace

SdlRuntime::SdlRuntime(bool initialized) noexcept : initialized_(initialized) {}

SdlRuntime::SdlRuntime(SdlRuntime&& other) noexcept
    : initialized_(std::exchange(other.initialized_, false)) {}

auto SdlRuntime::operator=(SdlRuntime&& other) noexcept -> SdlRuntime& {
    if (this != &other) {
        if (initialized_) {
            SDL_Quit();
        }
        initialized_ = std::exchange(other.initialized_, false);
    }
    return *this;
}

SdlRuntime::~SdlRuntime() {
    if (initialized_) {
        SDL_Quit();
    }
}

auto SdlRuntime::Create() -> Result<SdlRuntime> {
    if (!SDL_SetHintWithPriority(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, "0", SDL_HINT_OVERRIDE)) {
        return Result<SdlRuntime>::Err(MakeSdlError("SDL_SetHintWithPriority(show no-activate)"));
    }
    if (!SDL_SetHintWithPriority(SDL_HINT_WINDOW_ACTIVATE_WHEN_RAISED, "1", SDL_HINT_OVERRIDE)) {
        return Result<SdlRuntime>::Err(MakeSdlError("SDL_SetHintWithPriority(raise activates)"));
    }
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        return Result<SdlRuntime>::Err(MakeSdlError("SDL_Init"));
    }
    return Result<SdlRuntime>::Ok(SdlRuntime{true});
}

auto SdlRuntime::ObserveFor(std::chrono::milliseconds duration) -> Result<void> {
    if (!initialized_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "SDL runtime is not initialized",
                                 ErrorSubsystem::Platform);
    }
    const auto deadline = std::chrono::steady_clock::now() + duration;
    do {
        SDL_Event event{};
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now());
        const int timeout = static_cast<int>(std::clamp<std::int64_t>(remaining.count(), 0, 16));
        SDL_ClearError();
        if (!SDL_WaitEventTimeout(&event, timeout) && SDL_GetError()[0] != '\0') {
            return Result<void>::Err(MakeSdlError("SDL_WaitEventTimeout"));
        }
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) {
                return Result<void>::Ok();
            }
        }
    } while (std::chrono::steady_clock::now() < deadline);
    return Result<void>::Ok();
}

SdlWorkspaceWindow::SdlWorkspaceWindow(SDL_Window* window) noexcept : window_(window) {}

SdlWorkspaceWindow::SdlWorkspaceWindow(SdlWorkspaceWindow&& other) noexcept
    : window_(std::exchange(other.window_, nullptr)) {}

auto SdlWorkspaceWindow::operator=(SdlWorkspaceWindow&& other) noexcept -> SdlWorkspaceWindow& {
    if (this != &other) {
        if (window_ != nullptr) {
            SDL_DestroyWindow(window_);
        }
        window_ = std::exchange(other.window_, nullptr);
    }
    return *this;
}

SdlWorkspaceWindow::~SdlWorkspaceWindow() {
    if (window_ != nullptr) {
        SDL_DestroyWindow(window_);
    }
}

auto SdlWorkspaceWindow::Create(ProbeMode mode) -> Result<SdlWorkspaceWindow> {
    SDL_PropertiesID properties = SDL_CreateProperties();
    if (properties == 0) {
        return Result<SdlWorkspaceWindow>::Err(MakeSdlError("SDL_CreateProperties"));
    }

    const auto destroyProperties = [&properties]() {
        if (properties != 0) {
            SDL_DestroyProperties(properties);
            properties = 0;
        }
    };

    const bool propertiesApplied =
        SDL_SetStringProperty(properties, SDL_PROP_WINDOW_CREATE_TITLE_STRING,
                              "Duct S1-0 Workspace Probe") &&
        SDL_SetNumberProperty(properties, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, 1280) &&
        SDL_SetNumberProperty(properties, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, 720) &&
        SDL_SetBooleanProperty(properties, SDL_PROP_WINDOW_CREATE_RESIZABLE_BOOLEAN, true) &&
        SDL_SetBooleanProperty(properties, SDL_PROP_WINDOW_CREATE_HIGH_PIXEL_DENSITY_BOOLEAN,
                               true) &&
        SDL_SetBooleanProperty(properties, SDL_PROP_WINDOW_CREATE_HIDDEN_BOOLEAN, true);
    if (!propertiesApplied) {
        Error error = MakeSdlError("SDL_SetProperty(workspace create)");
        destroyProperties();
        return Result<SdlWorkspaceWindow>::Err(std::move(error));
    }

    if (mode == ProbeMode::Vulkan &&
        !SDL_SetBooleanProperty(properties, SDL_PROP_WINDOW_CREATE_VULKAN_BOOLEAN, true)) {
        Error error = MakeSdlError("SDL_SetBooleanProperty(Vulkan window)");
        destroyProperties();
        return Result<SdlWorkspaceWindow>::Err(std::move(error));
    }

    SDL_Window* window = SDL_CreateWindowWithProperties(properties);
    destroyProperties();
    if (window == nullptr) {
        return Result<SdlWorkspaceWindow>::Err(
            MakeSdlError("SDL_CreateWindowWithProperties(hidden workspace)"));
    }
    if (!SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED)) {
        Error error = MakeSdlError("SDL_SetWindowPosition(centered)");
        SDL_DestroyWindow(window);
        return Result<SdlWorkspaceWindow>::Err(std::move(error));
    }
    if ((SDL_GetWindowFlags(window) & SDL_WINDOW_HIDDEN) == 0) {
        SDL_DestroyWindow(window);
        return Result<SdlWorkspaceWindow>::Err(ErrorCode::InvalidState,
                                               "SDL workspace was not created hidden",
                                               ErrorSubsystem::Platform);
    }
    return Result<SdlWorkspaceWindow>::Ok(SdlWorkspaceWindow{window});
}

auto SdlWorkspaceWindow::ShowNoActivate() -> Result<void> {
    if (window_ == nullptr) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "SDL workspace window is not initialized",
                                 ErrorSubsystem::Platform);
    }
    if ((SDL_GetWindowFlags(window_) & SDL_WINDOW_HIDDEN) == 0) {
        return Result<void>::Err(ErrorCode::InvalidState, "SDL workspace window is already visible",
                                 ErrorSubsystem::Platform);
    }
    if (!SDL_ShowWindow(window_)) {
        return Result<void>::Err(MakeSdlError("SDL_ShowWindow"));
    }
    auto handleResult = NativeHandle();
    if (handleResult.IsErr()) {
        return Result<void>::Err(std::move(handleResult).TakeError());
    }
    if (!SetWindowPos(handleResult.Unwrap(), HWND_TOP, 0, 0, 0, 0,
                      SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER)) {
        return Result<void>::Err(
            MakeWin32ProbeError("SetWindowPos(show and raise without activation)", GetLastError()));
    }
    return Result<void>::Ok();
}

auto SdlWorkspaceWindow::Activate() -> Result<void> {
    if (window_ == nullptr) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "SDL workspace window is not initialized",
                                 ErrorSubsystem::Platform);
    }
    if ((SDL_GetWindowFlags(window_) & SDL_WINDOW_HIDDEN) != 0) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "SDL workspace window cannot activate while hidden",
                                 ErrorSubsystem::Platform);
    }
    if (!SDL_RaiseWindow(window_)) {
        return Result<void>::Err(MakeSdlError("SDL_RaiseWindow"));
    }
    return Result<void>::Ok();
}

auto SdlWorkspaceWindow::LogicalExtent() const -> Result<PixelExtent> {
    if (window_ == nullptr) {
        return Result<PixelExtent>::Err(ErrorCode::NotInitialized,
                                        "SDL workspace window is not initialized",
                                        ErrorSubsystem::Platform);
    }
    int width = 0;
    int height = 0;
    if (!SDL_GetWindowSize(window_, &width, &height)) {
        return Result<PixelExtent>::Err(MakeSdlError("SDL_GetWindowSize"));
    }
    return CheckedExtent(width, height, "SDL_GetWindowSize");
}

auto SdlWorkspaceWindow::PixelExtentValue() const -> Result<PixelExtent> {
    if (window_ == nullptr) {
        return Result<PixelExtent>::Err(ErrorCode::NotInitialized,
                                        "SDL workspace window is not initialized",
                                        ErrorSubsystem::Platform);
    }
    int width = 0;
    int height = 0;
    if (!SDL_GetWindowSizeInPixels(window_, &width, &height)) {
        return Result<PixelExtent>::Err(MakeSdlError("SDL_GetWindowSizeInPixels"));
    }
    return CheckedExtent(width, height, "SDL_GetWindowSizeInPixels");
}

auto SdlWorkspaceWindow::NativeHandle() const -> Result<HWND> {
    if (window_ == nullptr) {
        return Result<HWND>::Err(ErrorCode::NotInitialized,
                                 "SDL workspace window is not initialized",
                                 ErrorSubsystem::Platform);
    }
    const SDL_PropertiesID properties = SDL_GetWindowProperties(window_);
    if (properties == 0) {
        return Result<HWND>::Err(MakeSdlError("SDL_GetWindowProperties"));
    }
    auto window = static_cast<HWND>(
        SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    if (window == nullptr) {
        return Result<HWND>::Err(ErrorCode::PlatformFailure,
                                 "SDL window does not expose a Win32 HWND",
                                 ErrorSubsystem::Platform);
    }
    return Result<HWND>::Ok(window);
}

bool SdlWorkspaceWindow::IsHidden() const noexcept {
    return window_ != nullptr && (SDL_GetWindowFlags(window_) & SDL_WINDOW_HIDDEN) != 0;
}

} // namespace duct::startup_handoff_probe
