#include "platform.h"
#include "event.h"
#include "vulkan_surface.h"
#include "window.h"
#include "timer.h"
#include "sdl3/sdl3_event_converter.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

namespace duct {
namespace platform {

// ── Platform::Impl ──────────────────────────────────────────────

struct Platform::Impl {
    bool shouldQuit = false;
    bool sdlInitialized = false;
    EventQueue eventQueue{EventQueue::kDefaultCapacity};
    std::vector<Event> frameEvents;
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
    impl->sdlInitialized = true;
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
    if (impl_ && impl_->sdlInitialized) {
        SDL_Quit();
    }
}

auto Platform::CreateWindow(const WindowDesc& desc) -> Result<Window> {
    if (!impl_ || !impl_->sdlInitialized) {
        return Result<Window>::Err(ErrorCode::Unknown,
                                   "Platform not initialized");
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
        SDL_SetBooleanProperty(props,
                               SDL_PROP_WINDOW_CREATE_HIGH_PIXEL_DENSITY_BOOLEAN, true);
    }

    // Duct Engine is Vulkan-only — always enable Vulkan surface support.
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

void Platform::PollEvents() {
    if (!impl_) return;

    impl_->eventQueue.Clear();

    SDL_Event sdlEvent;
    while (SDL_PollEvent(&sdlEvent)) {
        Event event{};
        if (sdl3::ConvertEvent(sdlEvent, event)) {
            // Check for quit/close events to set shouldQuit
            if (event.type == EventType::Quit ||
                event.type == EventType::WindowClose) {
                impl_->shouldQuit = true;
            }
            (void)impl_->eventQueue.Push(event);
        }
    }

    impl_->frameEvents = impl_->eventQueue.Drain();
}

bool Platform::ShouldQuit() const noexcept {
    return impl_ ? impl_->shouldQuit : true;
}

const std::vector<Event>& Platform::GetEvents() const noexcept {
    static const std::vector<Event> kEmpty;
    return impl_ ? impl_->frameEvents : kEmpty;
}

// ── Window::Impl ────────────────────────────────────────────────

struct Window::Impl {
    SDL_Window* window = nullptr;

    explicit Impl(SDL_Window* w) : window(w) {}
    ~Impl() {
        if (window) {
            SDL_DestroyWindow(window);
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

auto Window::GetLogicalSize() const -> std::pair<std::uint32_t, std::uint32_t> {
    if (!impl_ || !impl_->window) return {0, 0};
    int w = 0, h = 0;
    SDL_GetWindowSize(impl_->window, &w, &h);
    return {static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h)};
}

auto Window::GetFramebufferSize() const -> std::pair<std::uint32_t, std::uint32_t> {
    if (!impl_ || !impl_->window) return {0, 0};
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(impl_->window, &w, &h);
    return {static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h)};
}

bool Window::IsMinimized() const noexcept {
    if (!impl_ || !impl_->window) return false;
    return (SDL_GetWindowFlags(impl_->window) & SDL_WINDOW_MINIMIZED) != 0;
}

void* Window::GetNativeHandle() const noexcept {
    if (!impl_ || !impl_->window) return nullptr;
    return static_cast<void*>(impl_->window);
}

// ── Vulkan Surface Bridge ────────────────────────────────────────

auto CreateVulkanSurface(VkInstance instance, const Window& window)
    -> Result<VkSurfaceKHR> {
    auto* sdlWindow = static_cast<SDL_Window*>(window.GetNativeHandle());
    if (!sdlWindow) {
        return Result<VkSurfaceKHR>::Err(ErrorCode::Unknown,
                                         "Window has no native handle");
    }

    VkSurfaceKHR surface = VK_NULL_HANDLE;
    if (!SDL_Vulkan_CreateSurface(sdlWindow, instance, nullptr, &surface)) {
        return Result<VkSurfaceKHR>::Err(ErrorCode::Unknown,
                                         std::string("SDL_Vulkan_CreateSurface failed: ") +
                                             SDL_GetError());
    }

    return Result<VkSurfaceKHR>::Ok(surface);
}

auto GetRequiredVulkanInstanceExtensions(const Window& /*window*/)
    -> std::vector<const char*> {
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

} // namespace platform
} // namespace duct
