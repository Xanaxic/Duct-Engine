#include "engine/platform/platform.h"

#include "engine/core/log/log.h"
#include "engine/platform/event.h"
#include "engine/platform/sdl3/sdl3_event_converter.h"
#include "engine/platform/sdl3/window_sdl3_internal.h"

#include <SDL3/SDL.h>

#include <chrono>
#include <string>
#include <unordered_map>
#include <vector>

namespace duct::platform {

struct Platform::Impl {
    bool shouldQuit_ = false;
    bool sdlInitialized_ = false;
    EventQueue eventQueue_{EventQueue::kDefaultCapacity};
    std::vector<Event> frameEvents_;
    Uint32 interactiveResizeEventType_ = 0;
#if !defined(_WIN32)
    struct ResizeQuietState {
        std::chrono::steady_clock::time_point lastResize{};
        bool active = false;
    };
    std::unordered_map<std::uint32_t, ResizeQuietState> resizeQuietStates_;
#endif
};

auto Platform::Create(const PlatformInitDesc& desc) -> Result<Platform> {
    SDL_SetAppMetadata(desc.appName, "0.1.0", "com.duct.engine");

    std::uint32_t flags = SDL_INIT_VIDEO | SDL_INIT_EVENTS;
    if (desc.enableGamepad) {
        flags |= SDL_INIT_GAMEPAD;
    }

    if (!SDL_Init(flags)) {
        return Result<Platform>::Err(ErrorCode::PlatformFailure,
                                     std::string("SDL_Init failed: ") + SDL_GetError(),
                                     duct::ErrorSubsystem::Platform);
    }

    auto impl = std::make_unique<Impl>();
    impl->sdlInitialized_ = true;
    impl->interactiveResizeEventType_ = SDL_RegisterEvents(1);
    if (impl->interactiveResizeEventType_ < SDL_EVENT_USER) {
        SDL_Quit();
        return Result<Platform>::Err(ErrorCode::PlatformFailure,
                                     std::string("SDL_RegisterEvents failed: ") + SDL_GetError(),
                                     duct::ErrorSubsystem::Platform);
    }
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
        return Result<Window>::Err(ErrorCode::NotInitialized, "Platform not initialized",
                                   duct::ErrorSubsystem::Platform);
    }

    if (desc.width == 0 || desc.height == 0) {
        return Result<Window>::Err(ErrorCode::InvalidData,
                                   "Window width and height must be greater than zero",
                                   duct::ErrorSubsystem::Platform);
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
        return Result<Window>::Err(ErrorCode::PlatformFailure,
                                   std::string("SDL_CreateWindowWithProperties failed: ") +
                                       SDL_GetError(),
                                   duct::ErrorSubsystem::Platform);
    }

    Window window{std::make_unique<Window::Impl>(sdlWindow, impl_->interactiveResizeEventType_)};
    auto constraints = window.SetSizeConstraints(desc.sizeConstraints);
    if (constraints.IsErr()) {
        return duct::PropagateError(std::move(constraints).TakeError(),
                                    "CreateWindow size constraints failed");
    }
    if (desc.sizeConstraints.minimumWidth == 0 || desc.sizeConstraints.minimumHeight == 0) {
        return Result<Window>::Err(ErrorCode::InvalidData,
                                   "Window minimum dimensions must be greater than zero",
                                   duct::ErrorSubsystem::Platform);
    }
    if (desc.chromeMode != WindowChromeMode::NativeDecorated) {
        auto chromeMode = window.SetChromeMode(desc.chromeMode);
        if (chromeMode.IsErr()) {
            return duct::PropagateError(std::move(chromeMode).TakeError(),
                                        "CreateWindow chrome mode failed");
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
        Result<void> convertResult = Result<void>::Ok();
        if (sdlEvent.type == impl_->interactiveResizeEventType_) {
            Event event{};
            event.type = sdlEvent.user.code == 1 ? EventType::WindowInteractiveResizeBegin
                                                 : EventType::WindowInteractiveResizeEnd;
            event.windowId = sdlEvent.user.windowID;
            converted.push_back(event);
        } else {
#if !defined(_WIN32)
            const bool resizeEvent = sdlEvent.type == SDL_EVENT_WINDOW_RESIZED ||
                                     sdlEvent.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED;
            if (resizeEvent) {
                auto& quiet = impl_->resizeQuietStates_[sdlEvent.window.windowID];
                if (!quiet.active) {
                    quiet.active = true;
                    Event resizeBegin{};
                    resizeBegin.type = EventType::WindowInteractiveResizeBegin;
                    resizeBegin.windowId = sdlEvent.window.windowID;
                    converted.push_back(resizeBegin);
                }
                quiet.lastResize = std::chrono::steady_clock::now();
            }
#endif
            convertResult = sdl3::ConvertEvent(sdlEvent, converted);
        }

        if (convertResult.IsErr()) {
            if (!hadError) {
                hadError = true;
                firstError = std::string(convertResult.GetError().Message());
            }
            DUCT_LOG_WARN(log::Category{"Platform"}, "SDL event converter error: %s",
                          std::string(convertResult.GetError().Message()).c_str());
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
                    firstError = std::string(pushResult.GetError().Message());
                }
                DUCT_LOG_WARN(log::Category{"Platform"}, "Event queue overflow: %s",
                              std::string(pushResult.GetError().Message()).c_str());
                queueFull = true;
                break;
            }
        }
    }

#if !defined(_WIN32)
    constexpr auto kResizeQuietPeriod = std::chrono::milliseconds(120);
    const auto now = std::chrono::steady_clock::now();
    for (auto& [windowId, quiet] : impl_->resizeQuietStates_) {
        if (!quiet.active || now - quiet.lastResize < kResizeQuietPeriod) {
            continue;
        }
        quiet.active = false;
        Event resizeEnd{};
        resizeEnd.type = EventType::WindowInteractiveResizeEnd;
        resizeEnd.windowId = windowId;
        auto pushResult = impl_->eventQueue_.Push(resizeEnd);
        if (pushResult.IsErr() && !hadError) {
            hadError = true;
            firstError = std::string(pushResult.GetError().Message());
        }
    }
#endif

    impl_->frameEvents_ = impl_->eventQueue_.Drain();

    if (hadError) {
        return Result<void>::Err(ErrorCode::PlatformFailure, std::move(firstError),
                                 duct::ErrorSubsystem::Platform);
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
