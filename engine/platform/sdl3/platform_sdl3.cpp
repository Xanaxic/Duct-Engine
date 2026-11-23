#include "engine/platform/platform.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/platform/event.h"
#include "engine/platform/sdl3/display_snapshot_sdl3_internal.h"
#include "engine/platform/sdl3/event_wait_sdl3_internal.h"
#include "engine/platform/sdl3/multi_window_capabilities_sdl3_internal.h"
#include "engine/platform/sdl3/platform_lifetime_sdl3_internal.h"
#include "engine/platform/sdl3/pointer_routing_sdl3_internal.h"
#include "engine/platform/sdl3/resize_event_policy_sdl3_internal.h"
#include "engine/platform/sdl3/sdl3_event_converter.h"
#include "engine/platform/sdl3/video_driver_policy_sdl3_internal.h"
#include "engine/platform/sdl3/window_registry_sdl3_internal.h"
#include "engine/platform/sdl3/window_sdl3_internal.h"
#include "engine/platform/sdl3/window_surface_policy_sdl3_internal.h"

#include <SDL3/SDL.h>

#if defined(_WIN32)
#include <dwmapi.h>
#endif

#include <atomic>
#include <chrono>
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace duct::platform {

namespace {
constexpr log::Category kLogCategory{"Platform"};

constexpr std::size_t kMaxDiscardedWindowEventDiagnosticsPerPoll = 8;

[[nodiscard]] auto IsPointerPositionEvent(Uint32 eventType) noexcept -> bool {
    return eventType == SDL_EVENT_MOUSE_MOTION || eventType == SDL_EVENT_MOUSE_BUTTON_DOWN ||
           eventType == SDL_EVENT_MOUSE_BUTTON_UP || eventType == SDL_EVENT_MOUSE_WHEEL;
}

std::atomic_bool gSdlPlatformOwned{false};
detail::SdlWindowGenerationDomain gSdlWindowGenerationDomain;

class SdlPlatformOwnership final {
  public:
    [[nodiscard]] static auto TryAcquire() -> std::unique_ptr<SdlPlatformOwnership> {
        auto ownership = std::unique_ptr<SdlPlatformOwnership>(new SdlPlatformOwnership());
        bool expected = false;
        if (!gSdlPlatformOwned.compare_exchange_strong(expected, true, std::memory_order_acq_rel,
                                                       std::memory_order_acquire)) {
            return nullptr;
        }
        ownership->owns_ = true;
        return ownership;
    }

    ~SdlPlatformOwnership() {
        if (owns_) {
            gSdlPlatformOwned.store(false, std::memory_order_release);
        }
    }

    SdlPlatformOwnership(const SdlPlatformOwnership&) = delete;
    auto operator=(const SdlPlatformOwnership&) -> SdlPlatformOwnership& = delete;

  private:
    SdlPlatformOwnership() = default;

    bool owns_ = false;
};

class SdlWindowActivationOwnership final {
  public:
    [[nodiscard]] static auto TryAcquire()
        -> Result<std::unique_ptr<SdlWindowActivationOwnership>> {
        const char* currentShow = SDL_GetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN);
        std::optional<std::string> originalShow;
        if (currentShow != nullptr) {
            originalShow.emplace(currentShow);
        }
        const char* currentRaise = SDL_GetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_RAISED);
        std::optional<std::string> originalRaise;
        if (currentRaise != nullptr) {
            originalRaise.emplace(currentRaise);
        }

        auto ownership = std::unique_ptr<SdlWindowActivationOwnership>(
            new SdlWindowActivationOwnership(std::move(originalShow), std::move(originalRaise)));

        (void)SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, "0");
        if (SDL_GetHintBoolean(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, true)) {
            return Result<std::unique_ptr<SdlWindowActivationOwnership>>::Err(
                ErrorCode::PlatformFailure,
                "SDL show-activation policy is overridden; per-window NoActivate cannot be honored",
                duct::ErrorSubsystem::Platform);
        }
        (void)SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_RAISED, "1");
        if (!SDL_GetHintBoolean(SDL_HINT_WINDOW_ACTIVATE_WHEN_RAISED, false)) {
            return Result<std::unique_ptr<SdlWindowActivationOwnership>>::Err(
                ErrorCode::PlatformFailure,
                "SDL raise-activation policy is overridden; per-window Activate cannot be honored",
                duct::ErrorSubsystem::Platform);
        }
        return Result<std::unique_ptr<SdlWindowActivationOwnership>>::Ok(std::move(ownership));
    }

    ~SdlWindowActivationOwnership() {
        RestoreHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_RAISED, originalRaise_, "raise-activation");
        RestoreHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, originalShow_, "show-activation");
    }

    SdlWindowActivationOwnership(const SdlWindowActivationOwnership&) = delete;
    auto operator=(const SdlWindowActivationOwnership&) -> SdlWindowActivationOwnership& = delete;

  private:
    static void RestoreHint(const char* name, const std::optional<std::string>& original,
                            const char* label) noexcept {
        const bool restored =
            original.has_value() ? SDL_SetHint(name, original->c_str()) : SDL_ResetHint(name);
        const char* effective = SDL_GetHint(name);
        const bool effectiveMatches =
            original.has_value() ? effective != nullptr && std::string_view{effective} == *original
                                 : effective == nullptr;
        if (!restored && !effectiveMatches) {
            DUCT_LOG_ERROR(kLogCategory, "Failed to restore SDL %s policy: %s", label,
                           SDL_GetError());
        }
    }

    SdlWindowActivationOwnership(std::optional<std::string> originalShow,
                                 std::optional<std::string> originalRaise)
        : originalShow_(std::move(originalShow)), originalRaise_(std::move(originalRaise)) {}

    std::optional<std::string> originalShow_;
    std::optional<std::string> originalRaise_;
};

[[nodiscard]] auto SetCreateBoolean(SDL_PropertiesID properties, const char* name, bool value,
                                    std::string_view label) -> Result<void> {
    if (!SDL_SetBooleanProperty(properties, name, value)) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL window ") + std::string(label) +
                                     " property failed: " + SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto SetCreateNumber(SDL_PropertiesID properties, const char* name, Sint64 value,
                                   std::string_view label) -> Result<void> {
    if (!SDL_SetNumberProperty(properties, name, value)) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL window ") + std::string(label) +
                                     " property failed: " + SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto SetCreateString(SDL_PropertiesID properties, const char* name, const char* value,
                                   std::string_view label) -> Result<void> {
    if (!SDL_SetStringProperty(properties, name, value)) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL window ") + std::string(label) +
                                     " property failed: " + SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto SetCreatePointer(SDL_PropertiesID properties, const char* name, void* value,
                                    std::string_view label) -> Result<void> {
    if (!SDL_SetPointerProperty(properties, name, value)) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL window ") + std::string(label) +
                                     " property failed: " + SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ApplyWindowCreateProperties(SDL_PropertiesID properties, const WindowDesc& desc,
                                               bool hidden, bool utility, SDL_Window* parentWindow)
    -> Result<void> {
    auto result =
        SetCreateString(properties, SDL_PROP_WINDOW_CREATE_TITLE_STRING, desc.title, "title");
    if (result.IsErr()) {
        return result;
    }
    result = SetCreateNumber(properties, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER,
                             static_cast<Sint64>(desc.width), "width");
    if (result.IsErr()) {
        return result;
    }
    result = SetCreateNumber(properties, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER,
                             static_cast<Sint64>(desc.height), "height");
    if (result.IsErr()) {
        return result;
    }
    result = SetCreateBoolean(properties, SDL_PROP_WINDOW_CREATE_RESIZABLE_BOOLEAN, desc.resizable,
                              "resizable");
    if (result.IsErr()) {
        return result;
    }
    result = SetCreateBoolean(properties, SDL_PROP_WINDOW_CREATE_HIGH_PIXEL_DENSITY_BOOLEAN,
                              desc.highDpi, "high-pixel-density");
    if (result.IsErr()) {
        return result;
    }
    result = SetCreateBoolean(properties, SDL_PROP_WINDOW_CREATE_TRANSPARENT_BOOLEAN,
                              desc.transparentFramebuffer, "transparent-framebuffer");
    if (result.IsErr()) {
        return result;
    }
    result = SetCreateBoolean(properties, SDL_PROP_WINDOW_CREATE_HIDDEN_BOOLEAN, hidden, "hidden");
    if (result.IsErr()) {
        return result;
    }
    result = SetCreateBoolean(properties, SDL_PROP_WINDOW_CREATE_FOCUSABLE_BOOLEAN, desc.focusable,
                              "focusable");
    if (result.IsErr()) {
        return result;
    }
    result = SetCreateBoolean(properties, SDL_PROP_WINDOW_CREATE_ALWAYS_ON_TOP_BOOLEAN,
                              desc.alwaysOnTop, "always-on-top");
    if (result.IsErr()) {
        return result;
    }
    result =
        SetCreateBoolean(properties, SDL_PROP_WINDOW_CREATE_UTILITY_BOOLEAN, utility, "utility");
    if (result.IsErr()) {
        return result;
    }
    if (parentWindow != nullptr) {
        result = SetCreatePointer(properties, SDL_PROP_WINDOW_CREATE_PARENT_POINTER, parentWindow,
                                  "parent");
        if (result.IsErr()) {
            return result;
        }
    }
    if (!desc.initialPosition.has_value()) {
        return Result<void>::Ok();
    }
    result = SetCreateNumber(properties, SDL_PROP_WINDOW_CREATE_X_NUMBER,
                             static_cast<Sint64>(desc.initialPosition->x), "x");
    if (result.IsErr()) {
        return result;
    }
    return SetCreateNumber(properties, SDL_PROP_WINDOW_CREATE_Y_NUMBER,
                           static_cast<Sint64>(desc.initialPosition->y), "y");
}

[[nodiscard]] auto LookupStatusName(detail::SdlWindowEventLookupStatus status) noexcept -> const
    char* {
    switch (status) {
    case detail::SdlWindowEventLookupStatus::Live:
        return "live";
    case detail::SdlWindowEventLookupStatus::Unknown:
        return "unknown";
    case detail::SdlWindowEventLookupStatus::Retired:
        return "retired";
    case detail::SdlWindowEventLookupStatus::PredatesLiveWindow:
        return "predates-live-window";
    case detail::SdlWindowEventLookupStatus::AmbiguousAfterReuse:
        return "ambiguous-after-reuse";
    }
    return "invalid";
}

#if !defined(_WIN32)
[[nodiscard]] auto IsPrimaryPointerButtonPressed(SDL_Window* window) noexcept -> bool {
    SDL_Window* mouseFocus = SDL_GetMouseFocus();
    if (mouseFocus == nullptr || mouseFocus != window) {
        return false;
    }
    const SDL_MouseButtonFlags buttons = SDL_GetGlobalMouseState(nullptr, nullptr);
    return (buttons & SDL_BUTTON_LMASK) != 0;
}
#endif
} // namespace

struct Platform::Impl {
    explicit Impl(std::size_t eventQueueCapacity)
        : eventQueue_(eventQueueCapacity), windowRegistry_(&gSdlWindowGenerationDomain) {}

    ~Impl() {
        if (sdlInitialized_) {
            const bool ownerThread =
                platformLifetime_ && std::this_thread::get_id() == platformLifetime_->ownerThread;
            if (!ownerThread) {
                DUCT_LOG_ERROR(
                    kLogCategory,
                    "Platform destroyed off its owner thread; SDL cleanup is best-effort");
            } else {
                auto relativeRelease = relativePointer_.Release();
                if (relativeRelease.IsErr()) {
                    DUCT_LOG_ERROR_OBJECT(kLogCategory, relativeRelease.GetError());
                }
                auto captureRelease = pointerCapture_.Release();
                if (captureRelease.IsErr()) {
                    DUCT_LOG_ERROR_OBJECT(kLogCategory, captureRelease.GetError());
                }
            }
            if (windowRegistry_.GetLeaseCount() != 0) {
                DUCT_LOG_ERROR(
                    kLogCategory,
                    "Platform destroyed with %zu live Window lease(s); owner order violated",
                    windowRegistry_.GetLeaseCount());
            }
            if (platformLifetime_) {
                platformLifetime_->sdlAlive = false;
                platformLifetime_->registry = nullptr;
                platformLifetime_->pointerCapture = nullptr;
                platformLifetime_->relativePointer = nullptr;
            }
            SDL_Quit();
            sdlInitialized_ = false;
            // SDL_Quit may rewrite hint values. Restore the caller's exact process-global state
            // only after SDL has finished its own teardown mutations.
            pointerRoutingOwnership_.reset();
            windowActivationOwnership_.reset();
        }
    }

    /// Drops every pointer ownership this Platform holds after the event pump failed. A faulted
    /// poll cannot prove native pointer state, so a hidden cursor or a stuck capture must not
    /// outlive it.
    void ReleasePointerOwnershipOnFault() noexcept {
        auto relativeRelease = relativePointer_.Release();
        if (relativeRelease.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(kLogCategory, relativeRelease.GetError());
        }
        auto captureRelease = pointerCapture_.Release();
        if (captureRelease.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(kLogCategory, captureRelease.GetError());
        }
    }

    // Declaration order is intentional: the process-global ownership guard must release last,
    // after outstanding Window generations and scoped SDL hints have been retired/restored.
    std::unique_ptr<SdlPlatformOwnership> sdlOwnership_;
    std::unique_ptr<SdlWindowActivationOwnership> windowActivationOwnership_;
    std::unique_ptr<detail::SdlPointerRoutingOwnership> pointerRoutingOwnership_;
    PointerRoutingPolicy pointerRouting_ = PointerRoutingPolicy::SingleWindowDefault;
    detail::SdlPointerCaptureController pointerCapture_;
    detail::SdlRelativePointerController relativePointer_;
    bool eventPumpActive_ = false;
    bool shouldQuit_ = false;
    bool sdlInitialized_ = false;
    EventQueue eventQueue_;
    std::vector<Event> frameEvents_;
    Uint32 interactiveResizeEventType_ = 0;
    detail::SdlWindowRegistry windowRegistry_;
    std::shared_ptr<detail::SdlPlatformLifetimeState> platformLifetime_;
};

auto Platform::Create(const InitDesc& desc) -> Result<Platform> {
    auto sdlOwnership = SdlPlatformOwnership::TryAcquire();
    if (!sdlOwnership) {
        return Result<Platform>::Err(
            ErrorCode::AlreadyExists,
            "Only one live Platform may own SDL initialization and event pumping per process",
            duct::ErrorSubsystem::Platform);
    }

    if (desc.appName == nullptr || desc.appName[0] == '\0') {
        return Result<Platform>::Err(ErrorCode::InvalidData,
                                     "Platform application name must not be null or empty",
                                     duct::ErrorSubsystem::Platform);
    }
    if (desc.eventQueueCapacity == 0) {
        return Result<Platform>::Err(ErrorCode::InvalidData,
                                     "Platform event queue capacity must be greater than zero",
                                     duct::ErrorSubsystem::Platform);
    }

    auto pointerRoutingOwnership = detail::SdlPointerRoutingOwnership::Acquire(desc.pointerRouting);
    if (pointerRoutingOwnership.IsErr()) {
        return Result<Platform>::Err(std::move(pointerRoutingOwnership).TakeError());
    }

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

    if (!SDL_SetAppMetadata(desc.appName, "0.1.0", "com.duct.engine")) {
        return Result<Platform>::Err(ErrorCode::PlatformFailure,
                                     std::string("SDL_SetAppMetadata failed: ") + SDL_GetError(),
                                     duct::ErrorSubsystem::Platform);
    }

    auto windowActivationOwnership = SdlWindowActivationOwnership::TryAcquire();
    if (windowActivationOwnership.IsErr()) {
        return Result<Platform>::Err(std::move(windowActivationOwnership).TakeError());
    }

    auto impl = std::make_unique<Impl>(desc.eventQueueCapacity);
    impl->windowActivationOwnership_ = std::move(windowActivationOwnership).Unwrap();
    impl->pointerRoutingOwnership_ = std::move(pointerRoutingOwnership).Unwrap();
    impl->pointerRouting_ = desc.pointerRouting;
    impl->sdlOwnership_ = std::move(sdlOwnership);

    std::uint32_t flags = SDL_INIT_VIDEO | SDL_INIT_EVENTS;
    if (desc.enableGamepad) {
        flags |= SDL_INIT_GAMEPAD;
    }

    if (!SDL_Init(flags)) {
        return Result<Platform>::Err(ErrorCode::PlatformFailure,
                                     std::string("SDL_Init failed: ") + SDL_GetError(),
                                     duct::ErrorSubsystem::Platform);
    }
    impl->sdlInitialized_ = true;

    const char* activePointerVideoDriver = SDL_GetCurrentVideoDriver();
    const MultiWindowCapabilities pointerCapabilities =
        activePointerVideoDriver != nullptr
            ? detail::ResolveSdlMultiWindowCapabilities(activePointerVideoDriver)
            : MultiWindowCapabilities{};
    impl->pointerCapture_.Configure(desc.pointerRouting == PointerRoutingPolicy::CrossWindowDrag &&
                                    pointerCapabilities.crossWindowPointerCapture);
    // Relative pointer mode is a per-window gesture facility and does not depend on the
    // process-global cross-window routing policy.
    impl->relativePointer_.Configure(pointerCapabilities.relativePointerMode);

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

    impl->interactiveResizeEventType_ = SDL_RegisterEvents(1);
    if (impl->interactiveResizeEventType_ < SDL_EVENT_USER) {
        return Result<Platform>::Err(ErrorCode::PlatformFailure,
                                     std::string("SDL_RegisterEvents failed: ") + SDL_GetError(),
                                     duct::ErrorSubsystem::Platform);
    }
    impl->platformLifetime_ = std::make_shared<detail::SdlPlatformLifetimeState>(
        detail::SdlPlatformLifetimeState{.registry = &impl->windowRegistry_,
                                         .pointerCapture = &impl->pointerCapture_,
                                         .relativePointer = &impl->relativePointer_,
                                         .ownerThread = std::this_thread::get_id(),
                                         .sdlAlive = true});
    return Result<Platform>::Ok(Platform(std::move(impl)));
}

Platform::Platform(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

Platform::Platform() noexcept = default;

Platform::Platform(Platform&& other) noexcept : impl_(std::move(other.impl_)) {}

auto Platform::operator=(Platform&& other) noexcept -> Platform& {
    if (this != &other) {
        impl_ = std::move(other.impl_);
    }
    return *this;
}

Platform::~Platform() = default;

auto Platform::SetClipboardText(std::string_view text) -> Result<void> {
    if (!impl_ || !impl_->sdlInitialized_)
        return Result<void>::Err(ErrorCode::NotInitialized, "Platform not initialized",
                                 ErrorSubsystem::Platform);
    if (!impl_->platformLifetime_ ||
        std::this_thread::get_id() != impl_->platformLifetime_->ownerThread)
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "SetClipboardText must run on the Platform owner thread",
                                 ErrorSubsystem::Platform);
    const std::string utf8{text};
    if (!SDL_SetClipboardText(utf8.c_str()))
        return Result<void>::Err(ErrorCode::PlatformFailure, SDL_GetError(),
                                 ErrorSubsystem::Platform);
    return Result<void>::Ok();
}

auto Platform::GetDisplays() const -> Result<std::vector<DisplaySnapshot>> {
    if (!impl_ || !impl_->sdlInitialized_) {
        return Result<std::vector<DisplaySnapshot>>::Err(
            ErrorCode::NotInitialized, "Platform not initialized", duct::ErrorSubsystem::Platform);
    }
    if (!impl_->platformLifetime_ ||
        std::this_thread::get_id() != impl_->platformLifetime_->ownerThread) {
        return Result<std::vector<DisplaySnapshot>>::Err(
            ErrorCode::InvalidState, "GetDisplays must run on the Platform owner thread",
            duct::ErrorSubsystem::Platform);
    }
    return detail::QuerySdlDisplaySnapshots();
}

auto Platform::GetMultiWindowCapabilities() const -> Result<MultiWindowCapabilities> {
    if (!impl_ || !impl_->sdlInitialized_) {
        return Result<MultiWindowCapabilities>::Err(
            ErrorCode::NotInitialized, "Platform not initialized", duct::ErrorSubsystem::Platform);
    }
    if (!impl_->platformLifetime_ ||
        std::this_thread::get_id() != impl_->platformLifetime_->ownerThread) {
        return Result<MultiWindowCapabilities>::Err(
            ErrorCode::InvalidState,
            "GetMultiWindowCapabilities must run on the Platform owner thread",
            duct::ErrorSubsystem::Platform);
    }
    const char* videoDriver = SDL_GetCurrentVideoDriver();
    if (videoDriver == nullptr || videoDriver[0] == '\0') {
        return Result<MultiWindowCapabilities>::Err(ErrorCode::PlatformFailure,
                                                    "SDL active video driver is unavailable",
                                                    duct::ErrorSubsystem::Platform);
    }
    return Result<MultiWindowCapabilities>::Ok(
        detail::ResolveSdlMultiWindowCapabilities(videoDriver));
}

auto Platform::GetPointerRoutingPolicy() const -> Result<PointerRoutingPolicy> {
    if (!impl_ || !impl_->sdlInitialized_) {
        return Result<PointerRoutingPolicy>::Err(
            ErrorCode::NotInitialized, "Platform not initialized", ErrorSubsystem::Platform);
    }
    if (!impl_->platformLifetime_ ||
        std::this_thread::get_id() != impl_->platformLifetime_->ownerThread) {
        return Result<PointerRoutingPolicy>::Err(
            ErrorCode::InvalidState,
            "GetPointerRoutingPolicy must run on the Platform owner thread",
            ErrorSubsystem::Platform);
    }
    return Result<PointerRoutingPolicy>::Ok(impl_->pointerRouting_);
}

auto Platform::GetGlobalPointerPosition() const -> Result<DesktopLogicalPosition> {
    if (!impl_ || !impl_->sdlInitialized_) {
        return Result<DesktopLogicalPosition>::Err(
            ErrorCode::NotInitialized, "Platform not initialized", ErrorSubsystem::Platform);
    }
    if (!impl_->platformLifetime_ ||
        std::this_thread::get_id() != impl_->platformLifetime_->ownerThread) {
        return Result<DesktopLogicalPosition>::Err(
            ErrorCode::InvalidState,
            "GetGlobalPointerPosition must run on the Platform owner thread",
            ErrorSubsystem::Platform);
    }
    const char* videoDriver = SDL_GetCurrentVideoDriver();
    if (videoDriver == nullptr ||
        !detail::ResolveSdlMultiWindowCapabilities(videoDriver).globalMousePosition) {
        return Result<DesktopLogicalPosition>::Err(
            ErrorCode::InvalidData,
            std::string("Global pointer position is unsupported by SDL video driver: ") +
                (videoDriver != nullptr ? videoDriver : "<none>"),
            ErrorSubsystem::Platform);
    }

    DesktopLogicalPosition position{};
    (void)SDL_GetGlobalMouseState(&position.x, &position.y);
    if (!std::isfinite(position.x) || !std::isfinite(position.y)) {
        return Result<DesktopLogicalPosition>::Err(
            ErrorCode::PlatformFailure, "SDL returned a non-finite global pointer position",
            ErrorSubsystem::Platform);
    }
    return Result<DesktopLogicalPosition>::Ok(position);
}

auto Platform::GetPointerFocusWindowId() const -> Result<std::optional<WindowId>> {
    if (!impl_ || !impl_->sdlInitialized_) {
        return Result<std::optional<WindowId>>::Err(
            ErrorCode::NotInitialized, "Platform not initialized", ErrorSubsystem::Platform);
    }
    if (!impl_->platformLifetime_ ||
        std::this_thread::get_id() != impl_->platformLifetime_->ownerThread) {
        return Result<std::optional<WindowId>>::Err(
            ErrorCode::InvalidState,
            "GetPointerFocusWindowId must run on the Platform owner thread",
            ErrorSubsystem::Platform);
    }
    const char* videoDriver = SDL_GetCurrentVideoDriver();
    if (videoDriver == nullptr ||
        !detail::ResolveSdlMultiWindowCapabilities(videoDriver).hoveredWindowIdentity) {
        return Result<std::optional<WindowId>>::Err(
            ErrorCode::InvalidData,
            std::string("Pointer-focus identity is unsupported by SDL video driver: ") +
                (videoDriver != nullptr ? videoDriver : "<none>"),
            ErrorSubsystem::Platform);
    }

#if defined(_WIN32)
    auto hoveredWindow = detail::GetWin32HoveredSdlWindow();
    if (hoveredWindow.IsErr()) {
        return Result<std::optional<WindowId>>::Err(std::move(hoveredWindow).TakeError());
    }
    SDL_Window* focus = hoveredWindow.Unwrap().value_or(nullptr);
#else
    SDL_Window* focus = SDL_GetMouseFocus();
#endif
    if (focus == nullptr) {
        return Result<std::optional<WindowId>>::Ok(std::nullopt);
    }
    return impl_->windowRegistry_.ResolveLiveWindow(focus).Map(
        [](WindowId id) { return std::optional<WindowId>{id}; });
}

auto Platform::SetPointerCapture(std::optional<WindowId> windowId)
    -> Result<PointerCaptureUpdateOutcome> {
    if (!impl_ || !impl_->sdlInitialized_) {
        return Result<PointerCaptureUpdateOutcome>::Err(
            ErrorCode::NotInitialized, "Platform not initialized", ErrorSubsystem::Platform);
    }
    if (!impl_->platformLifetime_ ||
        std::this_thread::get_id() != impl_->platformLifetime_->ownerThread) {
        return Result<PointerCaptureUpdateOutcome>::Err(
            ErrorCode::InvalidState, "SetPointerCapture must run on the Platform owner thread",
            ErrorSubsystem::Platform);
    }

    const char* videoDriver = SDL_GetCurrentVideoDriver();
    if (videoDriver == nullptr ||
        !detail::ResolveSdlMultiWindowCapabilities(videoDriver).crossWindowPointerCapture) {
        return Result<PointerCaptureUpdateOutcome>::Err(
            ErrorCode::InvalidData,
            std::string("Pointer capture is unsupported by SDL video driver: ") +
                (videoDriver != nullptr ? videoDriver : "<none>"),
            ErrorSubsystem::Platform);
    }
    if (impl_->pointerRouting_ != PointerRoutingPolicy::CrossWindowDrag) {
        return Result<PointerCaptureUpdateOutcome>::Err(
            ErrorCode::InvalidState,
            "Pointer capture requires Platform PointerRoutingPolicy::CrossWindowDrag",
            ErrorSubsystem::Platform);
    }
    if (!windowId.has_value()) {
        DUCT_TRY(impl_->pointerCapture_.Release());
        return Result<PointerCaptureUpdateOutcome>::Ok(PointerCaptureUpdateOutcome::Applied);
    }

    auto recordResult = impl_->windowRegistry_.ResolveLive(*windowId);
    if (recordResult.IsErr()) {
        return Result<PointerCaptureUpdateOutcome>::Err(
            std::move(recordResult).TakeError().WithContext("Pointer capture target is not live"));
    }
    const detail::SdlWindowRegistryRecord& record = recordResult.Unwrap().get();
    const SDL_MouseButtonFlags buttons = SDL_GetGlobalMouseState(nullptr, nullptr);
#if defined(_WIN32)
    auto hoveredWindow = detail::GetWin32HoveredSdlWindow();
    if (hoveredWindow.IsErr()) {
        return Result<PointerCaptureUpdateOutcome>::Err(std::move(hoveredWindow).TakeError());
    }
    if (hoveredWindow.Unwrap().value_or(nullptr) != record.window) {
        return Result<PointerCaptureUpdateOutcome>::Ok(
            PointerCaptureUpdateOutcome::DeferredFocusChanged);
    }
#endif
    return impl_->pointerCapture_.Begin(record.id, record.window, SDL_GetMouseFocus(), buttons);
}

auto Platform::CreateWindow(const WindowDesc& desc) -> Result<Window> {
    if (!impl_ || !impl_->sdlInitialized_) {
        return Result<Window>::Err(ErrorCode::NotInitialized, "Platform not initialized",
                                   duct::ErrorSubsystem::Platform);
    }
    if (!impl_->platformLifetime_ ||
        std::this_thread::get_id() != impl_->platformLifetime_->ownerThread) {
        return Result<Window>::Err(ErrorCode::InvalidState,
                                   "CreateWindow must run on the Platform owner thread",
                                   duct::ErrorSubsystem::Platform);
    }

    if (desc.title == nullptr) {
        return Result<Window>::Err(ErrorCode::InvalidData, "Window title must not be null",
                                   duct::ErrorSubsystem::Platform);
    }
    if (desc.width == 0 || desc.height == 0 ||
        desc.width > static_cast<std::uint32_t>(std::numeric_limits<int>::max()) ||
        desc.height > static_cast<std::uint32_t>(std::numeric_limits<int>::max())) {
        return Result<Window>::Err(ErrorCode::InvalidData,
                                   "Window dimensions must fit a positive native int",
                                   duct::ErrorSubsystem::Platform);
    }

    bool hidden = false;
    switch (desc.initialVisibility) {
    case WindowInitialVisibility::Visible:
        break;
    case WindowInitialVisibility::Deferred:
        hidden = true;
        break;
    default:
        return Result<Window>::Err(ErrorCode::InvalidData,
                                   "Unknown initial window visibility policy",
                                   duct::ErrorSubsystem::Platform);
    }

    bool utility = false;
    switch (desc.taskbarMode) {
    case WindowTaskbarMode::Normal:
        break;
    case WindowTaskbarMode::Utility:
        utility = true;
        break;
    default:
        return Result<Window>::Err(ErrorCode::InvalidData, "Unknown window taskbar mode",
                                   duct::ErrorSubsystem::Platform);
    }

    switch (desc.pointerInputMode) {
    case WindowPointerInputMode::Normal:
        break;
    case WindowPointerInputMode::Passthrough: {
        const char* driver = SDL_GetCurrentVideoDriver();
        if (driver == nullptr ||
            !detail::ResolveSdlMultiWindowCapabilities(driver).pointerInputPassthrough) {
            return Result<Window>::Err(
                ErrorCode::InvalidData,
                std::string("Pointer-input passthrough is unsupported by SDL video driver: ") +
                    (driver != nullptr ? driver : "<none>"),
                ErrorSubsystem::Platform);
        }
        break;
    }
    default:
        return Result<Window>::Err(ErrorCode::InvalidData, "Unknown window pointer-input mode",
                                   ErrorSubsystem::Platform);
    }

    SDL_Window* parentWindow = nullptr;
    if (desc.parent.has_value()) {
        auto parentResult = impl_->windowRegistry_.ResolveLive(*desc.parent);
        if (parentResult.IsErr()) {
            return Result<Window>::Err(std::move(parentResult)
                                           .TakeError()
                                           .WithContext("CreateWindow parent validation failed"));
        }
        parentWindow = parentResult.Unwrap().get().window;
    }

    if (desc.initialPosition.has_value()) {
        const char* driver = SDL_GetCurrentVideoDriver();
        if (driver == nullptr ||
            !detail::SupportsAbsoluteWindowPosition(std::string_view{driver})) {
            return Result<Window>::Err(
                ErrorCode::InvalidData,
                std::string(
                    "Initial absolute window position is unsupported by SDL video driver: ") +
                    (driver != nullptr ? driver : "<none>"),
                duct::ErrorSubsystem::Platform);
        }
    }

    SDL_PropertiesID props = SDL_CreateProperties();
    if (props == 0) {
        return Result<Window>::Err(ErrorCode::PlatformFailure,
                                   std::string("SDL_CreateProperties failed: ") + SDL_GetError(),
                                   duct::ErrorSubsystem::Platform);
    }
#if defined(_WIN32)
    // SDL's Windows backend gives SDL_WINDOW_UTILITY a private hidden owner even when an explicit
    // parent was requested. An owned top-level window is already excluded from the taskbar, so
    // preserve the real product owner instead of asking SDL to synthesize another one.
    const bool sdlUtility = utility && parentWindow == nullptr;
#else
    const bool sdlUtility = utility;
#endif
    auto propertiesResult =
        ApplyWindowCreateProperties(props, desc, hidden, sdlUtility, parentWindow);
    if (propertiesResult.IsErr()) {
        Error error = std::move(propertiesResult).TakeError();
        SDL_DestroyProperties(props);
        return Result<Window>::Err(std::move(error));
    }
#if !defined(_WIN32)
    if ((desc.chromeMode == WindowChromeMode::Borderless ||
         desc.chromeMode == WindowChromeMode::CustomEditorChrome) &&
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

    const std::uint64_t nativeCreationStartedAtNs = SDL_GetTicksNS();
    SDL_Window* sdlWindow = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);

    if (!sdlWindow) {
        return Result<Window>::Err(ErrorCode::PlatformFailure,
                                   std::string("SDL_CreateWindowWithProperties failed: ") +
                                       SDL_GetError(),
                                   duct::ErrorSubsystem::Platform);
    }
    if (desc.parent.has_value() && SDL_GetWindowParent(sdlWindow) != parentWindow) {
        SDL_DestroyWindow(sdlWindow);
        return Result<Window>::Err(ErrorCode::PlatformFailure,
                                   "SDL created a window without the requested parent relation",
                                   duct::ErrorSubsystem::Platform);
    }
    if (desc.transparentFramebuffer &&
        (SDL_GetWindowFlags(sdlWindow) & SDL_WINDOW_TRANSPARENT) == 0) {
        SDL_DestroyWindow(sdlWindow);
        return Result<Window>::Err(ErrorCode::PlatformFailure,
                                   "SDL did not create the requested transparent framebuffer",
                                   ErrorSubsystem::Platform);
    }
#if defined(_WIN32)
    if (desc.transparentFramebuffer) {
        const auto hwnd = static_cast<HWND>(SDL_GetPointerProperty(
            SDL_GetWindowProperties(sdlWindow), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
        const BOOL disableTransitions = TRUE;
        const HRESULT transitions =
            hwnd != nullptr ? DwmSetWindowAttribute(hwnd, DWMWA_TRANSITIONS_FORCEDISABLED,
                                                    &disableTransitions, sizeof(disableTransitions))
                            : E_HANDLE;
        if (FAILED(transitions)) {
            SDL_DestroyWindow(sdlWindow);
            return Result<Window>::Err(ErrorCode::PlatformFailure,
                                       "Cannot disable transparent window transitions: " +
                                           std::to_string(transitions),
                                       ErrorSubsystem::Platform);
        }
    }
#endif

    const SDL_WindowID sdlWindowId = SDL_GetWindowID(sdlWindow);
    if (sdlWindowId == 0) {
        const std::string message = std::string("SDL_GetWindowID failed: ") + SDL_GetError();
        SDL_DestroyWindow(sdlWindow);
        return Result<Window>::Err(ErrorCode::PlatformFailure, message,
                                   duct::ErrorSubsystem::Platform);
    }
    auto registration = impl_->windowRegistry_.Register(sdlWindow, sdlWindowId,
                                                        nativeCreationStartedAtNs, desc.parent);
    if (registration.IsErr()) {
        Error error = std::move(registration).TakeError();
        SDL_DestroyWindow(sdlWindow);
        return Result<Window>::Err(std::move(error));
    }

    Window window{std::make_unique<Window::Impl>(sdlWindow, impl_->interactiveResizeEventType_,
                                                 registration.Unwrap(), impl_->platformLifetime_)};
#if !defined(_WIN32)
    auto record = impl_->windowRegistry_.ResolveLive(window.Id());
    if (record.IsErr()) {
        return Result<Window>::Err(std::move(record).TakeError());
    }
    record.Unwrap().get().resizePolicy.SuppressInitialConfigure(
        detail::SdlResizeEventPolicy::Clock::now());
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
    if (desc.pointerInputMode != WindowPointerInputMode::Normal) {
        auto pointerInputMode = window.SetPointerInputMode(desc.pointerInputMode);
        if (pointerInputMode.IsErr()) {
            return duct::PropagateError(std::move(pointerInputMode).TakeError(),
                                        "CreateWindow pointer-input mode failed");
        }
    }
    return Result<Window>::Ok(std::move(window));
}

auto Platform::PollEvents() -> Result<void> {
    if (!impl_) {
        return Result<void>::Ok();
    }
    if (!impl_->platformLifetime_ ||
        std::this_thread::get_id() != impl_->platformLifetime_->ownerThread) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "PollEvents must run on the Platform owner thread",
                                 duct::ErrorSubsystem::Platform);
    }

    auto eventPumpGuardResult =
        detail::SdlEventPumpGuard::Acquire(impl_->eventPumpActive_, "PollEvents");
    if (eventPumpGuardResult.IsErr()) {
        return Result<void>::Err(std::move(eventPumpGuardResult).TakeError());
    }
    [[maybe_unused]] auto eventPumpGuard = std::move(eventPumpGuardResult).Unwrap();
    impl_->eventQueue_.Clear();

    std::vector<Event> converted;
    converted.reserve(4);

    std::string firstError;
    bool hadError = false;
    bool queueFull = false;
    std::size_t discardedWindowEvents = 0;

    const char* eventVideoDriver = SDL_GetCurrentVideoDriver();
    const MultiWindowCapabilities eventCapabilities =
        eventVideoDriver != nullptr ? detail::ResolveSdlMultiWindowCapabilities(eventVideoDriver)
                                    : MultiWindowCapabilities{};
    // Desktop coordinates must describe the event itself. Deriving them from the event-local
    // position and an ordered window origin requires both capabilities; an asynchronous global
    // pointer query would collapse multiple queued events onto one latest position.
    const bool desktopPointerPositionsSupported =
        eventCapabilities.absoluteWindowPosition && eventCapabilities.globalMousePosition;

    const auto rememberError = [&](const Error& error, const char* operation) {
        if (!hadError) {
            hadError = true;
            firstError = std::string(operation) + ": " + std::string(error.Message());
        }
    };

    const auto resolveWindowContext =
        [&](const SDL_Event& sourceEvent,
            SDL_WindowID sdlId) -> Result<std::optional<sdl3::EventWindowContext>> {
        if (sdlId == 0) {
            return Result<std::optional<sdl3::EventWindowContext>>::Err(
                ErrorCode::InvalidData,
                "Targeted SDL event has a zero window ID: " +
                    std::string(sdl3::EventTypeName(sourceEvent.type)),
                duct::ErrorSubsystem::Platform);
        }

        auto lookupResult =
            impl_->windowRegistry_.ClassifyEvent(sdlId, sourceEvent.common.timestamp);
        if (lookupResult.IsErr()) {
            return Result<std::optional<sdl3::EventWindowContext>>::Err(
                std::move(lookupResult).TakeError());
        }
        const detail::SdlWindowEventLookup lookup = lookupResult.Unwrap();
        if (lookup.status != detail::SdlWindowEventLookupStatus::Live) {
            ++discardedWindowEvents;
            if (discardedWindowEvents <= kMaxDiscardedWindowEventDiagnosticsPerPoll) {
                DUCT_LOG_WARN(kLogCategory, "Discarded targeted SDL event: nativeId=%u status=%s",
                              static_cast<unsigned>(sdlId), LookupStatusName(lookup.status));
            } else if (discardedWindowEvents == kMaxDiscardedWindowEventDiagnosticsPerPoll + 1U) {
                DUCT_LOG_WARN(kLogCategory,
                              "Further discarded targeted SDL events suppressed for this poll");
            }
            return Result<std::optional<sdl3::EventWindowContext>>::Ok(std::nullopt);
        }

        auto recordResult = impl_->windowRegistry_.ResolveLive(lookup.windowId);
        if (recordResult.IsErr()) {
            return Result<std::optional<sdl3::EventWindowContext>>::Err(
                std::move(recordResult).TakeError());
        }
        detail::SdlWindowRegistryRecord& record = recordResult.Unwrap().get();
        if (record.window == nullptr) {
            return Result<std::optional<sdl3::EventWindowContext>>::Err(
                ErrorCode::InvalidState, "Live SDL window registry record has no native window",
                duct::ErrorSubsystem::Platform);
        }

        if (sourceEvent.type == SDL_EVENT_WINDOW_MOVED) {
            record.desktopLogicalOrigin = WindowLogicalPosition{
                .x = static_cast<std::int32_t>(sourceEvent.window.data1),
                .y = static_cast<std::int32_t>(sourceEvent.window.data2),
            };
        }

        std::optional<WindowLogicalPosition> pointerDesktopOrigin;
        if (IsPointerPositionEvent(sourceEvent.type) && desktopPointerPositionsSupported) {
            if (!record.desktopLogicalOrigin.has_value()) {
                int x = 0;
                int y = 0;
                if (!SDL_GetWindowPosition(record.window, &x, &y)) {
                    return Result<std::optional<sdl3::EventWindowContext>>::Err(
                        ErrorCode::PlatformFailure,
                        std::string(
                            "SDL_GetWindowPosition failed while resolving pointer event: ") +
                            SDL_GetError(),
                        duct::ErrorSubsystem::Platform);
                }
                record.desktopLogicalOrigin = WindowLogicalPosition{
                    .x = static_cast<std::int32_t>(x),
                    .y = static_cast<std::int32_t>(y),
                };
            }
            pointerDesktopOrigin = record.desktopLogicalOrigin;
        }
        return Result<std::optional<sdl3::EventWindowContext>>::Ok(sdl3::EventWindowContext{
            .id = record.id,
            .nativeId = record.sdlId,
            .window = record.window,
            .desktopLogicalOrigin = pointerDesktopOrigin,
            .relativePointerActive = impl_->relativePointer_.IsActiveFor(record.id),
        });
    };

    SDL_Event sdlEvent;
    while (!queueFull && SDL_PollEvent(&sdlEvent)) {
        converted.clear();
        Result<void> convertResult = Result<void>::Ok();
        const bool customResizeEvent = sdlEvent.type == impl_->interactiveResizeEventType_;
        if (!customResizeEvent && sdl3::IsUnownedInputEvent(sdlEvent)) {
            // SDL key/pointer windowID names the window with keyboard/mouse focus, if any. There is
            // no typed Duct target to receive this event, so discard it without degrading the
            // whole poll or manufacturing a primary-window route.
            continue;
        }
        const SDL_WindowID nativeWindowId =
            customResizeEvent ? sdlEvent.user.windowID : sdl3::NativeWindowIdForEvent(sdlEvent);
        sdl3::EventWindowContext windowContext{};
        if (nativeWindowId != 0) {
            auto contextResult = resolveWindowContext(sdlEvent, nativeWindowId);
            if (contextResult.IsErr()) {
                rememberError(contextResult.GetError(), "SDL event window lookup failed");
                continue;
            }
            auto context = std::move(contextResult).Unwrap();
            if (!context.has_value()) {
                continue;
            }
            windowContext = *context;
        } else if (customResizeEvent) {
            rememberError(Error(ErrorCode::InvalidData,
                                "Interactive resize event has a zero SDL window ID",
                                duct::ErrorSubsystem::Platform),
                          "SDL event window lookup failed");
            continue;
        }

        Result<void> captureTransition = Result<void>::Ok();
        switch (sdlEvent.type) {
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            captureTransition =
                impl_->pointerCapture_.ObserveButtonDown(windowContext.id, sdlEvent.button.button);
            break;
        case SDL_EVENT_MOUSE_BUTTON_UP:
            captureTransition =
                impl_->pointerCapture_.ObserveButtonUp(windowContext.id, sdlEvent.button.button);
            break;
        case SDL_EVENT_WINDOW_FOCUS_LOST: {
            captureTransition = impl_->pointerCapture_.ObserveFocusLost(windowContext.id);
            // Relative mode only holds while the window has focus; releasing here keeps the
            // hidden cursor from surviving an alt-tab away from the editor.
            auto relativeTransition = impl_->relativePointer_.ObserveFocusLost(windowContext.id);
            if (relativeTransition.IsErr()) {
                rememberError(relativeTransition.GetError(),
                              "Relative pointer focus-loss release failed");
            }
            break;
        }
        default:
            break;
        }
        if (captureTransition.IsErr()) {
            rememberError(captureTransition.GetError(), "Pointer capture transition failed");
        }

        if (customResizeEvent) {
            const auto code = static_cast<detail::SdlResizeUserEventCode>(sdlEvent.user.code);
#if !defined(_WIN32)
            if (code == detail::SdlResizeUserEventCode::NonInteractiveTransition) {
                auto recordResult = impl_->windowRegistry_.ResolveLive(windowContext.id);
                if (recordResult.IsErr()) {
                    rememberError(recordResult.GetError(), "Resize policy lookup failed");
                    continue;
                }
                auto& policy = recordResult.Unwrap().get().resizePolicy;
                const auto action =
                    policy.Observe(detail::SdlResizeSignal::NonInteractiveTransition,
                                   detail::SdlResizeEventPolicy::Clock::now());
                if (action == detail::SdlResizeAction::EndInteractive) {
                    Event event{};
                    event.type = EventType::WindowInteractiveResizeEnd;
                    event.windowId = windowContext.id;
                    converted.push_back(event);
                }
            } else
#endif
                if (code == detail::SdlResizeUserEventCode::InteractiveBegin ||
                    code == detail::SdlResizeUserEventCode::InteractiveEnd) {
                Event event{};
                event.type = code == detail::SdlResizeUserEventCode::InteractiveBegin
                                 ? EventType::WindowInteractiveResizeBegin
                                 : EventType::WindowInteractiveResizeEnd;
                event.windowId = windowContext.id;
                converted.push_back(event);
            } else {
                convertResult = Result<void>::Err(ErrorCode::InvalidData,
                                                  "Unknown interactive resize event code",
                                                  duct::ErrorSubsystem::Platform);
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
                auto recordResult = impl_->windowRegistry_.ResolveLive(windowContext.id);
                if (recordResult.IsErr()) {
                    rememberError(recordResult.GetError(), "Resize policy lookup failed");
                    continue;
                }
                auto& policy = recordResult.Unwrap().get().resizePolicy;
                const auto action =
                    policy.Observe(detail::SdlResizeSignal::NonInteractiveTransition,
                                   detail::SdlResizeEventPolicy::Clock::now());
                if (action == detail::SdlResizeAction::EndInteractive) {
                    Event resizeEnd{};
                    resizeEnd.type = EventType::WindowInteractiveResizeEnd;
                    resizeEnd.windowId = windowContext.id;
                    converted.push_back(resizeEnd);
                }
            }
            const bool resizeEvent = sdlEvent.type == SDL_EVENT_WINDOW_RESIZED ||
                                     sdlEvent.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED;
            if (resizeEvent) {
                auto recordResult = impl_->windowRegistry_.ResolveLive(windowContext.id);
                if (recordResult.IsErr()) {
                    rememberError(recordResult.GetError(), "Resize policy lookup failed");
                    continue;
                }
                auto& record = recordResult.Unwrap().get();
                auto& policy = record.resizePolicy;
                const auto action = policy.Observe(detail::SdlResizeSignal::SizeChanged,
                                                   detail::SdlResizeEventPolicy::Clock::now(),
                                                   IsPrimaryPointerButtonPressed(record.window));
                if (action == detail::SdlResizeAction::BeginInteractive) {
                    Event resizeBegin{};
                    resizeBegin.type = EventType::WindowInteractiveResizeBegin;
                    resizeBegin.windowId = windowContext.id;
                    converted.push_back(resizeBegin);
                }
            }
#endif
            convertResult = sdl3::ConvertEvent(sdlEvent, windowContext, converted);
        }

        if (convertResult.IsErr()) {
            rememberError(convertResult.GetError(), "SDL event converter error");
            continue;
        }

        for (const Event& event : converted) {
            if (event.type == EventType::Quit) {
                auto relativeRelease = impl_->relativePointer_.Release();
                if (relativeRelease.IsErr()) {
                    rememberError(relativeRelease.GetError(),
                                  "Process quit relative pointer release failed");
                }
                auto captureRelease = impl_->pointerCapture_.Release();
                if (captureRelease.IsErr()) {
                    rememberError(captureRelease.GetError(),
                                  "Process quit pointer capture release failed");
                }
                impl_->shouldQuit_ = true;
            }

            auto pushResult = impl_->eventQueue_.PushCoalescing(event);
            if (pushResult.IsErr()) {
                rememberError(pushResult.GetError(), "Event queue overflow");
                queueFull = true;
                break;
            }
        }
    }

    if (impl_->pointerCapture_.Target().has_value()) {
        auto captureReconcile =
            impl_->pointerCapture_.ReconcileNativeState(SDL_GetGlobalMouseState(nullptr, nullptr));
        if (captureReconcile.IsErr()) {
            rememberError(captureReconcile.GetError(), "Pointer capture reconciliation failed");
        }
    }
    if (impl_->relativePointer_.Target().has_value()) {
        auto relativeReconcile = impl_->relativePointer_.ReconcileNativeState();
        if (relativeReconcile.IsErr()) {
            rememberError(relativeReconcile.GetError(), "Relative pointer reconciliation failed");
        }
    }

#if !defined(_WIN32)
    constexpr auto kResizeQuietPeriod = std::chrono::milliseconds(120);
    const auto now = detail::SdlResizeEventPolicy::Clock::now();
    impl_->windowRegistry_.ForEachLive([&](detail::SdlWindowRegistryRecord& record) {
        const bool primaryPointerPressed = IsPrimaryPointerButtonPressed(record.window);
        if (record.resizePolicy.ObservePrimaryPointerButton(primaryPointerPressed) ==
            detail::SdlResizeAction::EndInteractive) {
            Event resizeEnd{};
            resizeEnd.type = EventType::WindowInteractiveResizeEnd;
            resizeEnd.windowId = record.id;
            auto pushResult = impl_->eventQueue_.PushCoalescing(resizeEnd);
            if (pushResult.IsErr() && !hadError) {
                hadError = true;
                firstError = std::string(pushResult.GetError().Message());
            }
        }
        (void)record.resizePolicy.ObserveQuietPeriod(now, kResizeQuietPeriod);
    });
#endif

    impl_->frameEvents_ = impl_->eventQueue_.Drain();

    if (hadError) {
        impl_->ReleasePointerOwnershipOnFault();
        return Result<void>::Err(ErrorCode::PlatformFailure, std::move(firstError),
                                 duct::ErrorSubsystem::Platform);
    }
    auto completedPoll = impl_->windowRegistry_.CompleteSuccessfulPoll();
    if (completedPoll.IsErr()) {
        impl_->ReleasePointerOwnershipOnFault();
        return completedPoll;
    }
    return Result<void>::Ok();
}

auto Platform::WaitForEvents(std::chrono::milliseconds timeout) -> Result<EventWaitOutcome> {
    if (!impl_ || !impl_->sdlInitialized_) {
        return Result<EventWaitOutcome>::Err(ErrorCode::NotInitialized, "Platform not initialized",
                                             ErrorSubsystem::Platform);
    }
    if (!impl_->platformLifetime_ ||
        std::this_thread::get_id() != impl_->platformLifetime_->ownerThread) {
        return Result<EventWaitOutcome>::Err(ErrorCode::InvalidState,
                                             "WaitForEvents must run on the Platform owner thread",
                                             ErrorSubsystem::Platform);
    }

    auto eventPumpGuardResult =
        detail::SdlEventPumpGuard::Acquire(impl_->eventPumpActive_, "WaitForEvents");
    if (eventPumpGuardResult.IsErr()) {
        return Result<EventWaitOutcome>::Err(std::move(eventPumpGuardResult).TakeError());
    }
    [[maybe_unused]] auto eventPumpGuard = std::move(eventPumpGuardResult).Unwrap();
    return detail::WaitForSdlEvent(timeout);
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
