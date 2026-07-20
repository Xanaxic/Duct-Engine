#include "engine/platform/platform.h"

#include "engine/core/log/log.h"
#include "engine/platform/event.h"
#include "engine/platform/sdl3/resize_event_policy_sdl3_internal.h"
#include "engine/platform/sdl3/sdl3_event_converter.h"
#include "engine/platform/sdl3/video_driver_policy_sdl3_internal.h"
#include "engine/platform/sdl3/window_sdl3_internal.h"
#include "engine/platform/sdl3/window_surface_policy_sdl3_internal.h"

#include <SDL3/SDL.h>

#include <chrono>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace duct::platform {

namespace {
#if defined(DUCT_PLATFORM_LINUX)
constexpr log::Category kLogCategory{"Platform"};
#endif

#if !defined(_WIN32)
[[nodiscard]] auto IsPrimaryPointerButtonPressedForWindow(std::uint32_t windowId) noexcept -> bool {
    SDL_Window* mouseFocus = SDL_GetMouseFocus();
    if (mouseFocus == nullptr || SDL_GetWindowID(mouseFocus) != windowId) {
        return false;
    }
    const SDL_MouseButtonFlags buttons = SDL_GetGlobalMouseState(nullptr, nullptr);
    return (buttons & SDL_BUTTON_LMASK) != 0;
}
#endif
} // namespace

struct Platform::Impl {
    bool shouldQuit_ = false;
    bool sdlInitialized_ = false;
    EventQueue eventQueue_{EventQueue::kDefaultCapacity};
    std::vector<Event> frameEvents_;
    Uint32 interactiveResizeEventType_ = 0;
#if !defined(_WIN32)
    std::unordered_map<std::uint32_t, detail::SdlResizeEventPolicy> resizePolicies_;
#endif
};

auto Platform::Create(const PlatformInitDesc& desc) -> Result<Platform> {
    SDL_SetAppMetadata(desc.appName, "0.1.0", "com.duct.engine");

    auto videoDriverHint = detail::ResolveSdlVideoDriverHint(desc.windowSystemPreference);
    if (videoDriverHint.IsErr()) {
        return Result<Platform>::Err(std::move(videoDriverHint).TakeError());
    }
#if defined(DUCT_PLATFORM_LINUX)
    const auto requestedVideoDrivers = videoDriverHint.Unwrap();
    if (requestedVideoDrivers.has_value()) {
        const std::string requested{*requestedVideoDrivers};
        const bool hintApplied = SDL_SetHint(SDL_HINT_VIDEO_DRIVER, requested.c_str());
        const char* effectiveHint = SDL_GetHint(SDL_HINT_VIDEO_DRIVER);
        if (!hintApplied && (effectiveHint == nullptr || effectiveHint[0] == '\0')) {
            return Result<Platform>::Err(
                ErrorCode::PlatformFailure,
                std::string("SDL video-driver preference could not be applied: ") + SDL_GetError(),
                duct::ErrorSubsystem::Platform);
        }
        if (!hintApplied) {
            DUCT_LOG_WARN(kLogCategory, "SDL video-driver environment override is active: %s",
                          effectiveHint);
        }
    } else {
        // SDL hints survive SDL_Quit. Clear a preference left by an earlier
        // Project Manager run before creating the native-decorated Workspace.
        (void)SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
    }
#else
    if (videoDriverHint.Unwrap().has_value()) {
        return Result<Platform>::Err(ErrorCode::InvalidData,
                                     "Wayland preference is only supported on Linux",
                                     duct::ErrorSubsystem::Platform);
    }
#endif

    std::uint32_t flags = SDL_INIT_VIDEO | SDL_INIT_EVENTS;
    if (desc.enableGamepad) {
        flags |= SDL_INIT_GAMEPAD;
    }

    if (!SDL_Init(flags)) {
        return Result<Platform>::Err(ErrorCode::PlatformFailure,
                                     std::string("SDL_Init failed: ") + SDL_GetError(),
                                     duct::ErrorSubsystem::Platform);
    }

#if defined(DUCT_PLATFORM_LINUX)
    const char* activeVideoDriver = SDL_GetCurrentVideoDriver();
    const char* effectiveVideoDriverHint = SDL_GetHint(SDL_HINT_VIDEO_DRIVER);
    DUCT_LOG_INFO(kLogCategory, "SDL video driver: active=%s preference=%s",
                  activeVideoDriver != nullptr ? activeVideoDriver : "<none>",
                  effectiveVideoDriverHint != nullptr ? effectiveVideoDriverHint : "automatic");
    if (desc.windowSystemPreference == WindowSystemPreference::PreferWayland &&
        (activeVideoDriver == nullptr || std::string_view{activeVideoDriver} != "wayland")) {
        DUCT_LOG_WARN(kLogCategory, "Wayland unavailable; SDL selected fallback video driver: %s",
                      activeVideoDriver != nullptr ? activeVideoDriver : "<none>");
    }
#endif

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
    if (props == 0) {
        return Result<Window>::Err(ErrorCode::PlatformFailure,
                                   std::string("SDL_CreateProperties failed: ") + SDL_GetError(),
                                   duct::ErrorSubsystem::Platform);
    }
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
#if !defined(_WIN32)
    if (desc.chromeMode == WindowChromeMode::CustomEditorChrome &&
        !SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_BORDERLESS_BOOLEAN, true)) {
        const std::string message =
            std::string("SDL window borderless property failed: ") + SDL_GetError();
        SDL_DestroyProperties(props);
        return Result<Window>::Err(ErrorCode::PlatformFailure, message,
                                   duct::ErrorSubsystem::Platform);
    }
#endif

    auto surfaceIntent = detail::ApplySdlWindowSurfaceIntent(props, desc.surfaceIntent);
    if (surfaceIntent.IsErr()) {
        Error error = std::move(surfaceIntent).TakeError();
        SDL_DestroyProperties(props);
        return Result<Window>::Err(std::move(error));
    }

    SDL_Window* sdlWindow = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);

    if (!sdlWindow) {
        return Result<Window>::Err(ErrorCode::PlatformFailure,
                                   std::string("SDL_CreateWindowWithProperties failed: ") +
                                       SDL_GetError(),
                                   duct::ErrorSubsystem::Platform);
    }

    Window window{std::make_unique<Window::Impl>(sdlWindow, impl_->interactiveResizeEventType_)};
#if !defined(_WIN32)
    detail::SdlResizeEventPolicy initialResizePolicy;
    initialResizePolicy.SuppressInitialConfigure(detail::SdlResizeEventPolicy::Clock::now());
    impl_->resizePolicies_.insert_or_assign(SDL_GetWindowID(sdlWindow), initialResizePolicy);
#endif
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
#if !defined(_WIN32)
            const auto code = static_cast<detail::SdlResizeUserEventCode>(sdlEvent.user.code);
            if (code == detail::SdlResizeUserEventCode::NonInteractiveTransition) {
                auto& policy = impl_->resizePolicies_[sdlEvent.user.windowID];
                const auto action =
                    policy.Observe(detail::SdlResizeSignal::NonInteractiveTransition,
                                   detail::SdlResizeEventPolicy::Clock::now());
                if (action == detail::SdlResizeAction::EndInteractive) {
                    Event event{};
                    event.type = EventType::WindowInteractiveResizeEnd;
                    event.windowId = sdlEvent.user.windowID;
                    converted.push_back(event);
                }
            } else if (code == detail::SdlResizeUserEventCode::InteractiveBegin ||
                       code == detail::SdlResizeUserEventCode::InteractiveEnd)
#endif
            {
                Event event{};
                event.type =
                    sdlEvent.user.code ==
                            static_cast<Sint32>(detail::SdlResizeUserEventCode::InteractiveBegin)
                        ? EventType::WindowInteractiveResizeBegin
                        : EventType::WindowInteractiveResizeEnd;
                event.windowId = sdlEvent.user.windowID;
                converted.push_back(event);
            }
        } else {
#if !defined(_WIN32)
            const bool nonInteractiveTransition =
                sdlEvent.type == SDL_EVENT_WINDOW_MAXIMIZED ||
                sdlEvent.type == SDL_EVENT_WINDOW_RESTORED ||
                sdlEvent.type == SDL_EVENT_WINDOW_MINIMIZED ||
                sdlEvent.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN ||
                sdlEvent.type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN ||
                sdlEvent.type == SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED;
            if (nonInteractiveTransition) {
                auto& policy = impl_->resizePolicies_[sdlEvent.window.windowID];
                const auto action =
                    policy.Observe(detail::SdlResizeSignal::NonInteractiveTransition,
                                   detail::SdlResizeEventPolicy::Clock::now());
                if (action == detail::SdlResizeAction::EndInteractive) {
                    Event resizeEnd{};
                    resizeEnd.type = EventType::WindowInteractiveResizeEnd;
                    resizeEnd.windowId = sdlEvent.window.windowID;
                    converted.push_back(resizeEnd);
                }
            }
            const bool resizeEvent = sdlEvent.type == SDL_EVENT_WINDOW_RESIZED ||
                                     sdlEvent.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED;
            if (resizeEvent) {
                auto& policy = impl_->resizePolicies_[sdlEvent.window.windowID];
                const auto action = policy.Observe(
                    detail::SdlResizeSignal::SizeChanged,
                    detail::SdlResizeEventPolicy::Clock::now(),
                    IsPrimaryPointerButtonPressedForWindow(sdlEvent.window.windowID));
                if (action == detail::SdlResizeAction::BeginInteractive) {
                    Event resizeBegin{};
                    resizeBegin.type = EventType::WindowInteractiveResizeBegin;
                    resizeBegin.windowId = sdlEvent.window.windowID;
                    converted.push_back(resizeBegin);
                }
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
    const auto now = detail::SdlResizeEventPolicy::Clock::now();
    for (auto& [windowId, policy] : impl_->resizePolicies_) {
        const bool primaryPointerPressed = IsPrimaryPointerButtonPressedForWindow(windowId);
        if (policy.ObservePrimaryPointerButton(primaryPointerPressed) ==
            detail::SdlResizeAction::EndInteractive) {
            Event resizeEnd{};
            resizeEnd.type = EventType::WindowInteractiveResizeEnd;
            resizeEnd.windowId = windowId;
            auto pushResult = impl_->eventQueue_.Push(resizeEnd);
            if (pushResult.IsErr() && !hadError) {
                hadError = true;
                firstError = std::string(pushResult.GetError().Message());
            }
        }
        (void)policy.ObserveQuietPeriod(now, kResizeQuietPeriod);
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
