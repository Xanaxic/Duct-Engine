#include "platform.h"

#include "engine/core/log/log.h"

#include "event.h"
#include "sdl3/sdl3_event_converter.h"
#include "timer.h"
#include "vulkan_surface.h"
#include "window.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <string>
#include <vector>

namespace duct::platform {

// ── Platform::Impl ──────────────────────────────────────────────

struct Platform::Impl {
    bool shouldQuit_ = false;
    bool sdlInitialized_ = false;
    EventQueue eventQueue_{EventQueue::kDefaultCapacity};
    std::vector<Event> frameEvents_;
};

// ── Platform ────────────────────────────────────────────────────

auto Platform::Create(const PlatformInitDesc& desc) -> Result<Platform> {
    SDL_SetAppMetadata(desc.appName, "0.1.0", "com.duct.engine");

    std::uint32_t flags = SDL_INIT_VIDEO | SDL_INIT_EVENTS;
    if (desc.enableGamepad) {
        flags |= SDL_INIT_GAMEPAD;
    }

    if (!SDL_Init(flags)) {
        return Result<Platform>::Err(ErrorCode::Unknown,
                                     std::string("SDL_Init failed: ") + SDL_GetError());
    }

    auto impl = std::make_unique<Impl>();
    impl->sdlInitialized_ = true;
    return Result<Platform>::Ok(Platform(std::move(impl)));
}

Platform::Platform(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

Platform::Platform(Platform&& other) noexcept : impl_(std::move(other.impl_)) {}

auto Platform::operator=(Platform&& other) noexcept -> Platform& {
    if (this != &other) {
        impl_ = std::move(other.impl_);
    }
    return *this;
}

Platform::~Platform() {
    if (impl_ && impl_->sdlInitialized_) {
        SDL_Quit();
    }
}

auto Platform::CreateWindow(const WindowDesc& desc) -> Result<Window> {
    if (!impl_ || !impl_->sdlInitialized_) {
        return Result<Window>::Err(ErrorCode::Unknown, "Platform not initialized");
    }

    if (desc.width == 0 || desc.height == 0) {
        return Result<Window>::Err(ErrorCode::InvalidData,
                                   "Window width and height must be greater than zero");
    }

    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, desc.title);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER,
                          static_cast<Sint64>(desc.width));
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER,
                          static_cast<Sint64>(desc.height));

    if (desc.resizable) {
        SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_RESIZABLE_BOOLEAN, true);
    }
    if (desc.highDpi) {
        SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_HIGH_PIXEL_DENSITY_BOOLEAN, true);
    }

    // Current runtime surface path is Vulkan; future backends must add explicit surface plumbing.
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_VULKAN_BOOLEAN, true);

    SDL_Window* sdlWindow = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);

    if (!sdlWindow) {
        return Result<Window>::Err(ErrorCode::Unknown,
                                   std::string("SDL_CreateWindowWithProperties failed: ") +
                                       SDL_GetError());
    }

    auto windowImpl = std::make_unique<Window::Impl>(sdlWindow);
    return Result<Window>::Ok(Window(std::move(windowImpl)));
}

auto Platform::PollEvents() -> Result<void> {
    if (!impl_)
        return Result<void>::Ok();

    impl_->eventQueue_.Clear();

    // Batch of converted events from one SDL event — reused each iteration.
    std::vector<Event> converted;
    converted.reserve(4);

    std::string firstError;
    bool hadError = false;
    bool queueFull = false;

    SDL_Event sdlEvent;
    while (!queueFull && SDL_PollEvent(&sdlEvent)) {
        converted.clear();
        auto convertResult = sdl3::ConvertEvent(sdlEvent, converted);

        if (convertResult.IsErr()) {
            // Record the first converter error; continue processing other events
            // so that quit/close detection is not missed.
            if (!hadError) {
                hadError = true;
                firstError = std::string(convertResult.GetMessage());
            }
            DUCT_LOG_WARN(log::Category{"Platform"}, "SDL event converter error: %s",
                          std::string(convertResult.GetMessage()).c_str());
            continue;
        }

        for (const Event& event : converted) {
            // Quit/close detection must always happen regardless of push result.
            if (event.type == EventType::Quit || event.type == EventType::WindowClose) {
                impl_->shouldQuit_ = true;
            }

            auto pushResult = impl_->eventQueue_.Push(event);
            if (pushResult.IsErr()) {
                // Queue overflow is an explicit error — stop pushing this frame.
                if (!hadError) {
                    hadError = true;
                    firstError = std::string(pushResult.GetMessage());
                }
                DUCT_LOG_WARN(log::Category{"Platform"}, "Event queue overflow: %s",
                              std::string(pushResult.GetMessage()).c_str());
                queueFull = true;
                break;
            }
        }
    }

    impl_->frameEvents_ = impl_->eventQueue_.Drain();

    if (hadError) {
        return Result<void>::Err(ErrorCode::Unknown, std::move(firstError));
    }
    return Result<void>::Ok();
}

bool Platform::ShouldQuit() const noexcept {
    return impl_ ? impl_->shouldQuit_ : true;
}

const std::vector<Event>& Platform::GetEvents() const noexcept {
    static const std::vector<Event> kEmpty;
    return impl_ ? impl_->frameEvents_ : kEmpty;
}

// ── Window::Impl ────────────────────────────────────────────────

struct Window::Impl {
    SDL_Window* window_ = nullptr;

    explicit Impl(SDL_Window* w) : window_(w) {}
    ~Impl() {
        if (window_) {
            SDL_DestroyWindow(window_);
        }
    }

    Impl(const Impl&) = delete;
    auto operator=(const Impl&) -> Impl& = delete;
};

// ── Window ──────────────────────────────────────────────────────

Window::Window() noexcept = default;

Window::Window(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

Window::Window(Window&& other) noexcept : impl_(std::move(other.impl_)) {}

auto Window::operator=(Window&& other) noexcept -> Window& {
    if (this != &other) {
        impl_ = std::move(other.impl_);
    }
    return *this;
}

Window::~Window() = default;

auto Window::GetLogicalSize() const -> Result<std::pair<std::uint32_t, std::uint32_t>> {
    if (!impl_ || !impl_->window_) {
        return Result<std::pair<std::uint32_t, std::uint32_t>>::Err(ErrorCode::InvalidData,
                                                                    "Window is not initialized");
    }
    int w = 0;
    int h = 0;
    SDL_GetWindowSize(impl_->window_, &w, &h);
    return Result<std::pair<std::uint32_t, std::uint32_t>>::Ok(
        {static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h)});
}

auto Window::GetFramebufferSize() const -> Result<std::pair<std::uint32_t, std::uint32_t>> {
    if (!impl_ || !impl_->window_) {
        return Result<std::pair<std::uint32_t, std::uint32_t>>::Err(ErrorCode::InvalidData,
                                                                    "Window is not initialized");
    }
    int w = 0;
    int h = 0;
    SDL_GetWindowSizeInPixels(impl_->window_, &w, &h);
    return Result<std::pair<std::uint32_t, std::uint32_t>>::Ok(
        {static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h)});
}

bool Window::IsMinimized() const noexcept {
    if (!impl_ || !impl_->window_)
        return false;
    return (SDL_GetWindowFlags(impl_->window_) & SDL_WINDOW_MINIMIZED) != 0;
}

auto Window::GetNativeHandle() const -> Result<void*> {
    if (!impl_ || !impl_->window_) {
        return Result<void*>::Err(ErrorCode::InvalidData, "Window has no native handle");
    }
    return Result<void*>::Ok(static_cast<void*>(impl_->window_));
}

// ── Window text-input lifecycle ──────────────────────────────────

auto Window::SetTextInputEnabled(bool enabled) -> Result<void> {
    if (!impl_ || !impl_->window_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Window is not initialized");
    }

    if (enabled) {
        if (!SDL_StartTextInput(impl_->window_)) {
            return Result<void>::Err(ErrorCode::Unknown,
                                     std::string("SDL_StartTextInput failed: ") + SDL_GetError());
        }
    } else {
        if (!SDL_StopTextInput(impl_->window_)) {
            return Result<void>::Err(ErrorCode::Unknown,
                                     std::string("SDL_StopTextInput failed: ") + SDL_GetError());
        }
    }
    return Result<void>::Ok();
}

bool Window::IsTextInputEnabled() const noexcept {
    if (!impl_ || !impl_->window_)
        return false;
    return SDL_TextInputActive(impl_->window_);
}

auto Window::SetTextInputArea(const TextInputRect& rect, std::int32_t cursorPos) -> Result<void> {
    if (!impl_ || !impl_->window_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Window is not initialized");
    }

    SDL_Rect sdlRect{rect.x, rect.y, rect.width, rect.height};
    if (!SDL_SetTextInputArea(impl_->window_, &sdlRect, cursorPos)) {
        return Result<void>::Err(ErrorCode::Unknown,
                                 std::string("SDL_SetTextInputArea failed: ") + SDL_GetError());
    }
    return Result<void>::Ok();
}

// ── Window display scale ─────────────────────────────────────────

auto Window::GetDisplayScale() const -> Result<float> {
    if (!impl_ || !impl_->window_) {
        return Result<float>::Err(ErrorCode::InvalidData, "Window is not initialized");
    }

    const float scale = SDL_GetWindowDisplayScale(impl_->window_);
    if (scale == 0.0f) {
        return Result<float>::Err(ErrorCode::Unknown,
                                  std::string("SDL_GetWindowDisplayScale failed: ") +
                                      SDL_GetError());
    }
    return Result<float>::Ok(scale);
}

// ── Vulkan Surface Bridge ────────────────────────────────────────

auto CreateVulkanSurface(VkInstance instance, const Window& window) -> Result<VkSurfaceKHR> {
    auto nativeHandle = window.GetNativeHandle();
    if (nativeHandle.IsErr()) {
        return Result<VkSurfaceKHR>::Err(nativeHandle.GetError(),
                                         std::string(nativeHandle.GetMessage()));
    }
    auto* sdlWindow = static_cast<SDL_Window*>(nativeHandle.Unwrap());

    VkSurfaceKHR surface = VK_NULL_HANDLE;
    if (!SDL_Vulkan_CreateSurface(sdlWindow, instance, nullptr, &surface)) {
        return Result<VkSurfaceKHR>::Err(
            ErrorCode::Unknown, std::string("SDL_Vulkan_CreateSurface failed: ") + SDL_GetError());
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

// ── Free functions ──────────────────────────────────────────────

const char* BackendName() noexcept {
    return "SDL3";
}

} // namespace duct::platform
