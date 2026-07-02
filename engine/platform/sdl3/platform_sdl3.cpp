#include "engine/platform/platform.h"

#include "engine/core/log/log.h"
#include "engine/platform/event.h"
#include "engine/platform/sdl3/sdl3_event_converter.h"
#include "engine/platform/sdl3/window_sdl3_internal.h"

#include <SDL3/SDL.h>

#include <string>
#include <vector>

namespace duct::platform {

struct Platform::Impl {
    bool shouldQuit_ = false;
    bool sdlInitialized_ = false;
    EventQueue eventQueue_{EventQueue::kDefaultCapacity};
    std::vector<Event> frameEvents_;
};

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

    Window window{std::make_unique<Window::Impl>(sdlWindow)};
    if (desc.chromeMode != WindowChromeMode::NativeDecorated) {
        auto chromeMode = window.SetChromeMode(desc.chromeMode);
        if (chromeMode.IsErr()) {
            return Result<Window>::Err(chromeMode.GetError(),
                                       "CreateWindow chrome mode failed: " +
                                           std::string(chromeMode.GetMessage()));
        }
    }
    return Result<Window>::Ok(std::move(window));
}

auto Platform::PollEvents() -> Result<void> {
    if (!impl_) {
        return Result<void>::Ok();
    }

    impl_->eventQueue_.Clear();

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
            if (!hadError) {
                hadError = true;
                firstError = std::string(convertResult.GetMessage());
            }
            DUCT_LOG_WARN(log::Category{"Platform"}, "SDL event converter error: %s",
                          std::string(convertResult.GetMessage()).c_str());
            continue;
        }

        for (const Event& event : converted) {
            if (event.type == EventType::Quit || event.type == EventType::WindowClose) {
                impl_->shouldQuit_ = true;
            }

            auto pushResult = impl_->eventQueue_.Push(event);
            if (pushResult.IsErr()) {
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

const char* BackendName() noexcept {
    return "SDL3";
}

} // namespace duct::platform
