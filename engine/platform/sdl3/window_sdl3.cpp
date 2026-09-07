#include "engine/platform/sdl3/window_sdl3_internal.h"

#include "engine/core/log/log.h"
#include "engine/platform/sdl3/multi_window_capabilities_sdl3_internal.h"
#include "engine/platform/sdl3/pointer_routing_sdl3_internal.h"
#include "engine/platform/sdl3/resize_event_policy_sdl3_internal.h"
#include "engine/platform/sdl3/video_driver_policy_sdl3_internal.h"
#include "engine/platform/sdl3/window_registry_sdl3_internal.h"
#include "engine/platform/window_chrome_internal.h"

#if defined(_WIN32)
#include "engine/platform/win32/window_chrome_win32.h"
#endif

#include <SDL3/SDL.h>

#include <cmath>
#include <exception>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace duct::platform {

namespace {

constexpr log::Category kLogCategory{"Platform"};

[[nodiscard]] auto CurrentVideoDriverName() -> std::string {
    const char* driver = SDL_GetCurrentVideoDriver();
    return driver != nullptr ? std::string(driver) : std::string{};
}

[[nodiscard]] auto ValidateAbsoluteWindowPositionSupport(std::string_view operation)
    -> Result<void> {
    const char* driver = SDL_GetCurrentVideoDriver();
    if (driver != nullptr &&
        detail::SdlVideoDriverSupportsAbsoluteWindowPosition(std::string_view{driver})) {
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidData,
                             std::string(operation) +
                                 " is unsupported by the active SDL video driver: " +
                                 (driver != nullptr ? driver : "<none>"),
                             duct::ErrorSubsystem::Platform);
}

[[nodiscard]] auto MakeSdlWindowError(std::string_view operation) -> Error {
    return Error(ErrorCode::PlatformFailure, std::string(operation) + " failed: " + SDL_GetError(),
                 duct::ErrorSubsystem::Platform);
}

[[nodiscard]] auto IsValidHitTestRegion(WindowHitTestRegion region) noexcept -> bool {
    switch (region) {
    case WindowHitTestRegion::Client:
    case WindowHitTestRegion::Caption:
    case WindowHitTestRegion::ResizeLeft:
    case WindowHitTestRegion::ResizeRight:
    case WindowHitTestRegion::ResizeTop:
    case WindowHitTestRegion::ResizeBottom:
    case WindowHitTestRegion::ResizeTopLeft:
    case WindowHitTestRegion::ResizeTopRight:
    case WindowHitTestRegion::ResizeBottomLeft:
    case WindowHitTestRegion::ResizeBottomRight:
    case WindowHitTestRegion::MinimizeButton:
    case WindowHitTestRegion::MaximizeButton:
    case WindowHitTestRegion::CloseButton:
        return true;
    }
    return false;
}

[[nodiscard]] auto ValidateHitTestProvider(const WindowHitTestProvider& provider) -> Result<void> {
    if (provider.fallbackTitleBarHeight < 0 || provider.fallbackResizeBorder < 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Window hit-test fallback metrics must be non-negative",
                                 duct::ErrorSubsystem::Platform);
    }
    for (const auto& region : provider.regions) {
        if (!IsValidHitTestRegion(region.region)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Window hit-test provider has an invalid region",
                                     duct::ErrorSubsystem::Platform);
        }
        if (region.rect.width < 0 || region.rect.height < 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Window hit-test rect dimensions must be non-negative",
                                     duct::ErrorSubsystem::Platform);
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateSizeConstraints(const WindowSizeConstraints& constraints)
    -> Result<void> {
    if (constraints.minimumWidth == 0 || constraints.minimumHeight == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Window minimum dimensions must be greater than zero",
                                 duct::ErrorSubsystem::Platform);
    }
    if (constraints.workAreaPolicy == WindowWorkAreaPolicy::KeepAccessible &&
        (constraints.accessibleTitleBarHeight == 0 || constraints.accessibleHorizontalSpan == 0)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Accessible window constraints require non-zero title-bar and horizontal spans",
            duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

#if !defined(_WIN32)
[[nodiscard]] auto ToSdlHitTestResult(WindowHitTestRegion region) noexcept -> SDL_HitTestResult {
    switch (region) {
    case WindowHitTestRegion::Caption:
        return SDL_HITTEST_DRAGGABLE;
    case WindowHitTestRegion::ResizeLeft:
        return SDL_HITTEST_RESIZE_LEFT;
    case WindowHitTestRegion::ResizeRight:
        return SDL_HITTEST_RESIZE_RIGHT;
    case WindowHitTestRegion::ResizeTop:
        return SDL_HITTEST_RESIZE_TOP;
    case WindowHitTestRegion::ResizeBottom:
        return SDL_HITTEST_RESIZE_BOTTOM;
    case WindowHitTestRegion::ResizeTopLeft:
        return SDL_HITTEST_RESIZE_TOPLEFT;
    case WindowHitTestRegion::ResizeTopRight:
        return SDL_HITTEST_RESIZE_TOPRIGHT;
    case WindowHitTestRegion::ResizeBottomLeft:
        return SDL_HITTEST_RESIZE_BOTTOMLEFT;
    case WindowHitTestRegion::ResizeBottomRight:
        return SDL_HITTEST_RESIZE_BOTTOMRIGHT;
    case WindowHitTestRegion::Client:
    case WindowHitTestRegion::MinimizeButton:
    case WindowHitTestRegion::MaximizeButton:
    case WindowHitTestRegion::CloseButton:
        return SDL_HITTEST_NORMAL;
    }
    return SDL_HITTEST_NORMAL;
}
#endif

} // namespace

namespace detail {

auto BeginSdlWindowRetirement(SdlWindowRegistry& registry, WindowId id, SDL_Window* window,
                              std::uint64_t timestampNs, SdlWindowRetirementOperations operations)
    -> Result<WindowRetirementBeginReport> {
    if (window == nullptr || operations.getWindowFlags == nullptr ||
        operations.hideWindow == nullptr || operations.getError == nullptr) {
        return Result<WindowRetirementBeginReport>::Err(
            ErrorCode::InvalidData,
            "Window retirement requires a native Window and complete SDL operations",
            ErrorSubsystem::Platform);
    }

    auto quarantine = registry.BeginRetirement(id, timestampNs);
    if (quarantine.IsErr()) {
        return Result<WindowRetirementBeginReport>::Err(std::move(quarantine).TakeError());
    }

    WindowRetirementBeginReport report{};
    if ((operations.getWindowFlags(window) & SDL_WINDOW_HIDDEN) == 0 &&
        !operations.hideWindow(window)) {
        const char* diagnostic = operations.getError();
        report.nativeHideFailure.emplace(
            ErrorCode::PlatformFailure,
            std::string("Window entered retirement but SDL_HideWindow failed: ") +
                (diagnostic != nullptr && diagnostic[0] != '\0' ? diagnostic
                                                                : "<no SDL diagnostic>"),
            ErrorSubsystem::Platform);
    }
    return Result<WindowRetirementBeginReport>::Ok(std::move(report));
}

auto PointerOwnersReleased(const SdlPlatformLifetimeState& lifetime, WindowId id) noexcept -> bool {
    const auto captureTarget = lifetime.pointerCapture != nullptr
                                   ? lifetime.pointerCapture->Target()
                                   : std::optional<WindowId>{};
    const auto relativeTarget = lifetime.relativePointer != nullptr
                                    ? lifetime.relativePointer->Target()
                                    : std::optional<WindowId>{};
    return captureTarget != id && relativeTarget != id;
}

} // namespace detail

Window::Impl::Impl(SDL_Window* w, Uint32 interactiveResizeEventType, WindowId id,
                   std::shared_ptr<detail::SdlPlatformLifetimeState> platformLifetime)
    : window_(w), interactiveResizeEventType_(interactiveResizeEventType), id_(id),
      platformLifetime_(std::move(platformLifetime)) {
    chromeCapabilities_.videoDriver = CurrentVideoDriverName();
}

Window::Impl::~Impl() {
    if (window_ == nullptr) {
        return;
    }
    if (!platformLifetime_) {
        DUCT_LOG_ERROR(kLogCategory,
                       "Window lease outlived Platform; native cleanup skipped to avoid SDL UAF");
        window_ = nullptr;
        id_ = {};
        return;
    }
    if (std::this_thread::get_id() != platformLifetime_->ownerThread) {
        DUCT_LOG_ERROR(kLogCategory,
                       "Window destroyed off the Platform owner thread; native cleanup skipped");
        window_ = nullptr;
        id_ = {};
        return;
    }
    if (!platformLifetime_->sdlAlive || platformLifetime_->registry == nullptr) {
        DUCT_LOG_ERROR(kLogCategory,
                       "Window lease outlived Platform; native cleanup skipped to avoid SDL UAF");
        window_ = nullptr;
        id_ = {};
        return;
    }
    bool nativeDestroySafe = true;
    if (platformLifetime_->relativePointer != nullptr) {
        auto relativeRelease = platformLifetime_->relativePointer->ReleaseIfOwned(id_);
        if (relativeRelease.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(kLogCategory, relativeRelease.GetError());
        }
    }
    if (platformLifetime_->pointerCapture != nullptr) {
        auto captureRelease = platformLifetime_->pointerCapture->ReleaseIfOwned(id_);
        if (captureRelease.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(kLogCategory, captureRelease.GetError());
        }
    }
    nativeDestroySafe = nativeDestroySafe && detail::PointerOwnersReleased(*platformLifetime_, id_);
#if defined(_WIN32)
    DisableWin32CustomChrome();
    auto subclassRelease = ReleaseWin32WindowSubclass();
    if (subclassRelease.IsErr()) {
        DUCT_LOG_ERROR_OBJECT(kLogCategory, subclassRelease.GetError());
        AbandonWin32WindowSubclass();
    }
#else
    if (window_ != nullptr && chromeMode_ == WindowChromeMode::CustomEditorChrome) {
        (void)SDL_SetWindowHitTest(window_, nullptr, nullptr);
    }
#endif
    for (SDL_Cursor* cursor : cursors_) {
        if (cursor != nullptr) {
            SDL_DestroyCursor(cursor);
        }
    }
    while (auto child = platformLifetime_->registry->FindFirstChild(id_)) {
        DUCT_LOG_ERROR(
            kLogCategory,
            "Window lease destroyed before its %s child lease; detaching child to prevent "
            "recursive native destruction",
            child->lifecycle == detail::SdlWindowLifecycle::Live ? "live" : "retiring");
        if (child->window == nullptr || !SDL_SetWindowParent(child->window, nullptr)) {
            DUCT_LOG_ERROR(kLogCategory,
                           "Failed to detach child window during out-of-order destruction: %s",
                           SDL_GetError());
            nativeDestroySafe = false;
        }
        if (!platformLifetime_->registry->ClearParentForDestruction(child->id, id_)) {
            DUCT_LOG_ERROR(kLogCategory,
                           "Failed to clear child relation during out-of-order destruction");
            nativeDestroySafe = false;
            break;
        }
    }
    try {
        auto release = platformLifetime_->registry->Release(id_, SDL_GetTicksNS());
        if (release.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(kLogCategory, release.GetError());
            if (platformLifetime_->registry->MatchesLease(id_, window_)) {
                nativeDestroySafe = false;
            }
        }
    } catch (const std::exception& exception) {
        DUCT_LOG_ERROR(kLogCategory, "Window registry release threw an exception: %s",
                       exception.what());
        if (platformLifetime_->registry->MatchesLease(id_, window_)) {
            nativeDestroySafe = false;
        }
    } catch (...) {
        DUCT_LOG_ERROR(kLogCategory, "Window registry release threw an unknown exception");
        if (platformLifetime_->registry->MatchesLease(id_, window_)) {
            nativeDestroySafe = false;
        }
    }
    if (nativeDestroySafe) {
        SDL_DestroyWindow(window_);
    } else {
        if (!SDL_HideWindow(window_)) {
            DUCT_LOG_ERROR(kLogCategory,
                           "Failed to hide native window after unsafe destruction order: %s",
                           SDL_GetError());
        }
        DUCT_LOG_ERROR(kLogCategory,
                       "Native window cleanup deferred to Platform SDL shutdown to avoid UAF");
    }
    window_ = nullptr;
    id_ = {};
}

auto Window::Impl::ValidateLive(std::string_view operation) const -> Result<void> {
    if (window_ == nullptr || !id_.IsValid()) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 std::string(operation) + ": Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    if (!platformLifetime_) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 std::string(operation) + ": Window has no Platform owner",
                                 duct::ErrorSubsystem::Platform);
    }
    if (std::this_thread::get_id() != platformLifetime_->ownerThread) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 std::string(operation) +
                                     ": Window operation must run on the Platform owner thread",
                                 duct::ErrorSubsystem::Platform);
    }
    if (!platformLifetime_->sdlAlive || platformLifetime_->registry == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 std::string(operation) + ": owning Platform is no longer alive",
                                 duct::ErrorSubsystem::Platform);
    }

    auto recordResult = platformLifetime_->registry->ResolveLive(id_);
    if (recordResult.IsErr()) {
        return Result<void>::Err(std::move(recordResult).TakeError());
    }
    if (recordResult.Unwrap().get().window != window_) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 std::string(operation) +
                                     ": Window lease does not match its registry record",
                                 duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

#if !defined(_WIN32)
auto SDLCALL Window::Impl::SdlHitTest(SDL_Window* window, const SDL_Point* point,
                                      void* callbackData) noexcept -> SDL_HitTestResult {
    auto* impl = static_cast<Window::Impl*>(callbackData);
    if (impl == nullptr || window == nullptr || point == nullptr || impl->window_ != window) {
        return SDL_HITTEST_NORMAL;
    }

    int width = 0;
    int height = 0;
    if (!SDL_GetWindowSize(window, &width, &height)) {
        return SDL_HITTEST_NORMAL;
    }
    const WindowHitTestRegion region = detail::ResolveWindowHitTestRegion(
        impl->hitTestProvider_, width, height, point->x, point->y);
    const bool maximized = (SDL_GetWindowFlags(window) & SDL_WINDOW_MAXIMIZED) != 0;
    if (maximized && detail::IsResizeHitTestRegion(region)) {
        return SDL_HITTEST_NORMAL;
    }
    return ToSdlHitTestResult(region);
}

auto Window::Impl::EnableSdlCustomChrome() -> Result<void> {
    const bool wasBorderless = (SDL_GetWindowFlags(window_) & SDL_WINDOW_BORDERLESS) != 0;
    if (!SDL_SetWindowBordered(window_, false)) {
        return Result<void>::Err(MakeSdlWindowError("SDL_SetWindowBordered(false)"));
    }
    if (!SDL_SetWindowHitTest(window_, &Window::Impl::SdlHitTest, this)) {
        Error error = MakeSdlWindowError("SDL_SetWindowHitTest(enable)");
        if (!wasBorderless && !SDL_SetWindowBordered(window_, true)) {
            error =
                std::move(error).WithRelated(MakeSdlWindowError("SDL_SetWindowBordered(rollback)"));
        }
        return Result<void>::Err(std::move(error));
    }

    chromeMode_ = WindowChromeMode::CustomEditorChrome;
    chromeCapabilities_ = WindowChromeCapabilities{
        .nativeDecorated = false,
        .customEditorChrome = true,
        .nativeHandleAvailable = true,
        .clientChromeHitTest = true,
        .maximizeButtonActionOwner = WindowMaximizeButtonActionOwner::Client,
        .interactiveResizePresentationOwner = WindowInteractiveResizePresentationOwner::ProductUi,
        .videoDriver = CurrentVideoDriverName(),
        .diagnostic = "SDL3 client-decorated custom chrome active",
    };
    return Result<void>::Ok();
}

auto Window::Impl::PushNonInteractiveResizeTransition() -> Result<void> {
    if (interactiveResizeEventType_ < SDL_EVENT_USER || window_ == nullptr) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "Interactive resize event channel is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    const SDL_WindowID windowId = SDL_GetWindowID(window_);
    if (windowId == 0) {
        return Result<void>::Err(MakeSdlWindowError("SDL_GetWindowID"));
    }

    SDL_Event event{};
    event.user.type = interactiveResizeEventType_;
    event.user.windowID = windowId;
    event.user.code = static_cast<Sint32>(detail::SdlResizeUserEventCode::NonInteractiveTransition);
    if (!SDL_PushEvent(&event)) {
        return Result<void>::Err(MakeSdlWindowError("SDL_PushEvent(non-interactive resize)"));
    }
    return Result<void>::Ok();
}

auto Window::Impl::DisableSdlCustomChrome() -> Result<void> {
    if (!SDL_SetWindowHitTest(window_, nullptr, nullptr)) {
        return Result<void>::Err(MakeSdlWindowError("SDL_SetWindowHitTest(disable)"));
    }
    if (!SDL_SetWindowBordered(window_, true)) {
        Error error = MakeSdlWindowError("SDL_SetWindowBordered(true)");
        if (!SDL_SetWindowHitTest(window_, &Window::Impl::SdlHitTest, this)) {
            error =
                std::move(error).WithRelated(MakeSdlWindowError("SDL_SetWindowHitTest(rollback)"));
        }
        return Result<void>::Err(std::move(error));
    }
    return Result<void>::Ok();
}
#endif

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

auto Window::Id() const noexcept -> WindowId {
    return impl_ ? impl_->id_ : WindowId{};
}

auto Window::GetLogicalSize() const -> Result<std::pair<std::uint32_t, std::uint32_t>> {
    if (!impl_) {
        return Result<std::pair<std::uint32_t, std::uint32_t>>::Err(
            ErrorCode::NotInitialized, "Window is not initialized", duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("GetLogicalSize");
    if (validation.IsErr()) {
        return Result<std::pair<std::uint32_t, std::uint32_t>>::Err(
            std::move(validation).TakeError());
    }
    int w = 0;
    int h = 0;
    if (!SDL_GetWindowSize(impl_->window_, &w, &h)) {
        return Result<std::pair<std::uint32_t, std::uint32_t>>::Err(
            ErrorCode::PlatformFailure, std::string("SDL_GetWindowSize failed: ") + SDL_GetError(),
            duct::ErrorSubsystem::Platform);
    }
    return Result<std::pair<std::uint32_t, std::uint32_t>>::Ok(
        {static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h)});
}

auto Window::GetFramebufferSize() const -> Result<std::pair<std::uint32_t, std::uint32_t>> {
    if (!impl_) {
        return Result<std::pair<std::uint32_t, std::uint32_t>>::Err(
            ErrorCode::NotInitialized, "Window is not initialized", duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("GetFramebufferSize");
    if (validation.IsErr()) {
        return Result<std::pair<std::uint32_t, std::uint32_t>>::Err(
            std::move(validation).TakeError());
    }
    int w = 0;
    int h = 0;
    if (!SDL_GetWindowSizeInPixels(impl_->window_, &w, &h)) {
        return Result<std::pair<std::uint32_t, std::uint32_t>>::Err(
            ErrorCode::PlatformFailure,
            std::string("SDL_GetWindowSizeInPixels failed: ") + SDL_GetError(),
            duct::ErrorSubsystem::Platform);
    }
    return Result<std::pair<std::uint32_t, std::uint32_t>>::Ok(
        {static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h)});
}

auto Window::GetPixelDensity() const -> Result<float> {
    if (!impl_) {
        return Result<float>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                  duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("GetPixelDensity");
    if (validation.IsErr()) {
        return Result<float>::Err(std::move(validation).TakeError());
    }

    const float density = SDL_GetWindowPixelDensity(impl_->window_);
    if (!std::isfinite(density) || density <= 0.0F) {
        return Result<float>::Err(ErrorCode::PlatformFailure,
                                  std::string("SDL_GetWindowPixelDensity failed: ") +
                                      SDL_GetError(),
                                  duct::ErrorSubsystem::Platform);
    }
    return Result<float>::Ok(density);
}

auto Window::GetPosition() const -> Result<WindowLogicalPosition> {
    if (!impl_) {
        return Result<WindowLogicalPosition>::Err(
            ErrorCode::NotInitialized, "Window is not initialized", duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("GetPosition");
    if (validation.IsErr()) {
        return Result<WindowLogicalPosition>::Err(std::move(validation).TakeError());
    }
    auto capability = ValidateAbsoluteWindowPositionSupport("GetPosition");
    if (capability.IsErr()) {
        return Result<WindowLogicalPosition>::Err(std::move(capability).TakeError());
    }
    int x = 0;
    int y = 0;
    if (!SDL_GetWindowPosition(impl_->window_, &x, &y)) {
        return Result<WindowLogicalPosition>::Err(ErrorCode::PlatformFailure,
                                                  std::string("SDL_GetWindowPosition failed: ") +
                                                      SDL_GetError(),
                                                  duct::ErrorSubsystem::Platform);
    }
    return Result<WindowLogicalPosition>::Ok(WindowLogicalPosition{
        .x = static_cast<std::int32_t>(x), .y = static_cast<std::int32_t>(y)});
}

auto Window::SetPosition(WindowLogicalPosition position) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("SetPosition");
    if (validation.IsErr()) {
        return validation;
    }
    auto capability = ValidateAbsoluteWindowPositionSupport("SetPosition");
    if (capability.IsErr()) {
        return capability;
    }
    if (!SDL_SetWindowPosition(impl_->window_, static_cast<int>(position.x),
                               static_cast<int>(position.y))) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL_SetWindowPosition failed: ") + SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

auto Window::Show(WindowShowActivation activation) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("Show");
    if (validation.IsErr()) {
        return validation;
    }
    if (activation != WindowShowActivation::NoActivate &&
        activation != WindowShowActivation::Activate) {
        return Result<void>::Err(ErrorCode::InvalidData, "Unknown window show activation policy",
                                 duct::ErrorSubsystem::Platform);
    }

    const SDL_WindowFlags flags = SDL_GetWindowFlags(impl_->window_);
    if ((flags & SDL_WINDOW_HIDDEN) == 0) {
        return Result<void>::Err(ErrorCode::InvalidState, "Window is already visible",
                                 duct::ErrorSubsystem::Platform);
    }
    if (activation == WindowShowActivation::Activate && (flags & SDL_WINDOW_NOT_FOCUSABLE) != 0) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "A non-focusable window cannot be shown with activation",
                                 duct::ErrorSubsystem::Platform);
    }
    if (!SDL_ShowWindow(impl_->window_)) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL_ShowWindow failed: ") + SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
    if (activation == WindowShowActivation::Activate && !SDL_RaiseWindow(impl_->window_)) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("Window became visible but SDL_RaiseWindow failed: ") +
                                     SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

auto Window::Hide() -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("Hide");
    if (validation.IsErr()) {
        return validation;
    }
    if ((SDL_GetWindowFlags(impl_->window_) & SDL_WINDOW_HIDDEN) != 0) {
        return Result<void>::Err(ErrorCode::InvalidState, "Window is already hidden",
                                 duct::ErrorSubsystem::Platform);
    }
    if (!SDL_HideWindow(impl_->window_)) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL_HideWindow failed: ") + SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

auto Window::Activate() -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("Activate");
    if (validation.IsErr()) {
        return validation;
    }
    const SDL_WindowFlags flags = SDL_GetWindowFlags(impl_->window_);
    if ((flags & SDL_WINDOW_HIDDEN) != 0) {
        return Result<void>::Err(ErrorCode::InvalidState, "A hidden window cannot be activated",
                                 duct::ErrorSubsystem::Platform);
    }
    if ((flags & SDL_WINDOW_NOT_FOCUSABLE) != 0) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "A non-focusable window cannot be activated",
                                 duct::ErrorSubsystem::Platform);
    }
    if (!SDL_RaiseWindow(impl_->window_)) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL_RaiseWindow failed: ") + SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

auto Window::IsVisible() const -> Result<bool> {
    if (!impl_) {
        return Result<bool>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("IsVisible");
    if (validation.IsErr()) {
        return Result<bool>::Err(std::move(validation).TakeError());
    }
    return Result<bool>::Ok((SDL_GetWindowFlags(impl_->window_) & SDL_WINDOW_HIDDEN) == 0);
}

auto Window::IsFocused() const -> Result<bool> {
    if (!impl_) {
        return Result<bool>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("IsFocused");
    if (validation.IsErr()) {
        return Result<bool>::Err(std::move(validation).TakeError());
    }
    return Result<bool>::Ok((SDL_GetWindowFlags(impl_->window_) & SDL_WINDOW_INPUT_FOCUS) != 0);
}

auto Window::IsMinimized() const -> Result<bool> {
    if (!impl_) {
        return Result<bool>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("IsMinimized");
    if (validation.IsErr()) {
        return Result<bool>::Err(std::move(validation).TakeError());
    }
    return Result<bool>::Ok((SDL_GetWindowFlags(impl_->window_) & SDL_WINDOW_MINIMIZED) != 0);
}

auto Window::SetTitle(std::string_view title) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("SetTitle");
    if (validation.IsErr()) {
        return validation;
    }
    if (title.find('\0') != std::string_view::npos) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Window title must not contain embedded null bytes",
                                 duct::ErrorSubsystem::Platform);
    }
    const std::string ownedTitle{title};
    if (!SDL_SetWindowTitle(impl_->window_, ownedTitle.c_str())) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL_SetWindowTitle failed: ") + SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

auto Window::HasTransparentFramebuffer() const -> Result<bool> {
    if (!impl_) {
        return Result<bool>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("HasTransparentFramebuffer");
    if (validation.IsErr()) {
        return Result<bool>::Err(std::move(validation).TakeError());
    }
    return Result<bool>::Ok((SDL_GetWindowFlags(impl_->window_) & SDL_WINDOW_TRANSPARENT) != 0);
}

auto Window::SetOpacity(float opacity) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("SetOpacity");
    if (validation.IsErr()) {
        return validation;
    }
    if (!std::isfinite(opacity) || opacity < 0.0F || opacity > 1.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Window opacity must be finite and within [0, 1]",
                                 duct::ErrorSubsystem::Platform);
    }
    if (!SDL_SetWindowOpacity(impl_->window_, opacity)) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL_SetWindowOpacity failed: ") + SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

auto Window::SetAlwaysOnTop(bool alwaysOnTop) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("SetAlwaysOnTop");
    if (validation.IsErr()) {
        return validation;
    }
    if (!SDL_SetWindowAlwaysOnTop(impl_->window_, alwaysOnTop)) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL_SetWindowAlwaysOnTop failed: ") + SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

auto Window::SetParent(std::optional<WindowId> parent) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("SetParent");
    if (validation.IsErr()) {
        return validation;
    }

    auto changeResult = impl_->platformLifetime_->registry->PrepareParentChange(impl_->id_, parent);
    if (changeResult.IsErr()) {
        return Result<void>::Err(std::move(changeResult).TakeError());
    }
    const detail::SdlWindowParentChange change = changeResult.Unwrap();
    if (!SDL_SetWindowParent(change.childWindow, change.requestedParentWindow)) {
        Error error = MakeSdlWindowError("SDL_SetWindowParent");
        const SDL_Window* observedParent = SDL_GetWindowParent(change.childWindow);
        if (observedParent != change.previousParentWindow &&
            !SDL_SetWindowParent(change.childWindow, change.previousParentWindow)) {
            error = std::move(error).WithRelated(
                MakeSdlWindowError("SDL_SetWindowParent(rollback after failure)"));
        }
        return Result<void>::Err(std::move(error));
    }
    if (SDL_GetWindowParent(change.childWindow) != change.requestedParentWindow) {
        Error error(ErrorCode::PlatformFailure,
                    "SDL_SetWindowParent reported success without applying the requested relation",
                    duct::ErrorSubsystem::Platform);
        if (!SDL_SetWindowParent(change.childWindow, change.previousParentWindow)) {
            error = std::move(error).WithRelated(
                MakeSdlWindowError("SDL_SetWindowParent(rollback after verification failure)"));
        }
        return Result<void>::Err(std::move(error));
    }
    if (!impl_->platformLifetime_->registry->CommitParentChange(change)) {
        Error error(ErrorCode::InvalidState,
                    "Window parent registry changed during a main-thread native transition",
                    duct::ErrorSubsystem::Platform);
        if (!SDL_SetWindowParent(change.childWindow, change.previousParentWindow)) {
            error = std::move(error).WithRelated(
                MakeSdlWindowError("SDL_SetWindowParent(rollback after registry failure)"));
        }
        return Result<void>::Err(std::move(error));
    }
    return Result<void>::Ok();
}

auto Window::SetPointerInputMode(WindowPointerInputMode mode) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("SetPointerInputMode");
    if (validation.IsErr()) {
        return validation;
    }
    if (mode != WindowPointerInputMode::Normal && mode != WindowPointerInputMode::Passthrough) {
        return Result<void>::Err(ErrorCode::InvalidData, "Unknown window pointer-input mode",
                                 ErrorSubsystem::Platform);
    }
    if (mode == impl_->pointerInputMode_) {
        return Result<void>::Ok();
    }

    const char* driver = SDL_GetCurrentVideoDriver();
    if (mode == WindowPointerInputMode::Passthrough &&
        (driver == nullptr ||
         !detail::ResolveSdlMultiWindowCapabilities(driver).pointerInputPassthrough)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            std::string("Pointer-input passthrough is unsupported by SDL video driver: ") +
                (driver != nullptr ? driver : "<none>"),
            ErrorSubsystem::Platform);
    }

#if defined(_WIN32)
    return impl_->SetWin32PointerInputMode(mode);
#else
    return Result<void>::Err(ErrorCode::InvalidData,
                             "Pointer-input passthrough has no native backend implementation",
                             ErrorSubsystem::Platform);
#endif
}

auto Window::BeginRetirement() -> Result<WindowRetirementBeginReport> {
    if (!impl_) {
        return Result<WindowRetirementBeginReport>::Err(
            ErrorCode::NotInitialized, "Window is not initialized", ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("BeginRetirement");
    if (validation.IsErr()) {
        return Result<WindowRetirementBeginReport>::Err(std::move(validation).TakeError());
    }

    if (impl_->platformLifetime_->relativePointer != nullptr) {
        auto relativeRelease =
            impl_->platformLifetime_->relativePointer->ReleaseIfOwned(impl_->id_);
        if (relativeRelease.IsErr()) {
            return Result<WindowRetirementBeginReport>::Err(
                std::move(relativeRelease)
                    .TakeError()
                    .WithContext("BeginRetirement could not release relative pointer mode"));
        }
    }
    if (impl_->platformLifetime_->pointerCapture != nullptr) {
        auto captureRelease = impl_->platformLifetime_->pointerCapture->ReleaseIfOwned(impl_->id_);
        if (captureRelease.IsErr()) {
            return Result<WindowRetirementBeginReport>::Err(
                std::move(captureRelease)
                    .TakeError()
                    .WithContext("BeginRetirement could not release pointer capture"));
        }
    }

    return detail::BeginSdlWindowRetirement(*impl_->platformLifetime_->registry, impl_->id_,
                                            impl_->window_, SDL_GetTicksNS());
}

auto Window::GetNativeHandle() const -> Result<void*> {
    if (!impl_) {
        return Result<void*>::Err(ErrorCode::InvalidData, "Window has no native handle",
                                  duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("GetNativeHandle");
    if (validation.IsErr()) {
        return Result<void*>::Err(std::move(validation).TakeError());
    }
    return Result<void*>::Ok(static_cast<void*>(impl_->window_));
}

auto Window::SetChromeMode(WindowChromeMode mode) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("SetChromeMode");
    if (validation.IsErr()) {
        return validation;
    }
    if (mode == impl_->chromeMode_) {
        return Result<void>::Ok();
    }
    if (mode == WindowChromeMode::NativeDecorated) {
        if (impl_->chromeMode_ == WindowChromeMode::Borderless) {
            if (!SDL_SetWindowBordered(impl_->window_, true)) {
                return Result<void>::Err(ErrorCode::PlatformFailure,
                                         std::string("SDL_SetWindowBordered(true) failed: ") +
                                             SDL_GetError(),
                                         duct::ErrorSubsystem::Platform);
            }
        } else {
#if defined(_WIN32)
            impl_->DisableWin32CustomChrome();
#else
            auto disabled = impl_->DisableSdlCustomChrome();
            if (disabled.IsErr()) {
                return disabled;
            }
#endif
        }
        impl_->hitTestProvider_.reset();
        impl_->chromeMode_ = WindowChromeMode::NativeDecorated;
        impl_->chromeCapabilities_ = WindowChromeCapabilities{
            .nativeDecorated = true,
            .nativeHandleAvailable = true,
            .videoDriver = CurrentVideoDriverName(),
            .diagnostic = "Native decorated SDL3 window",
        };
        return Result<void>::Ok();
    }
    if (mode == WindowChromeMode::Borderless) {
        if (impl_->chromeMode_ == WindowChromeMode::CustomEditorChrome) {
#if defined(_WIN32)
            impl_->DisableWin32CustomChrome();
#else
            auto disabled = impl_->DisableSdlCustomChrome();
            if (disabled.IsErr()) {
                return disabled;
            }
#endif
            impl_->hitTestProvider_.reset();
        }
        if (!SDL_SetWindowBordered(impl_->window_, false)) {
            return Result<void>::Err(ErrorCode::PlatformFailure,
                                     std::string("SDL_SetWindowBordered(false) failed: ") +
                                         SDL_GetError(),
                                     duct::ErrorSubsystem::Platform);
        }
        impl_->chromeMode_ = WindowChromeMode::Borderless;
        impl_->chromeCapabilities_ = WindowChromeCapabilities{
            .nativeDecorated = false,
            .borderless = true,
            .nativeHandleAvailable = true,
            .videoDriver = CurrentVideoDriverName(),
            .diagnostic = "Borderless SDL3 window",
        };
        return Result<void>::Ok();
    }
    if (mode != WindowChromeMode::CustomEditorChrome) {
        return Result<void>::Err(ErrorCode::InvalidData, "Unsupported window chrome mode",
                                 duct::ErrorSubsystem::Platform);
    }
    if (impl_->chromeMode_ == WindowChromeMode::Borderless &&
        !SDL_SetWindowBordered(impl_->window_, true)) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL_SetWindowBordered(true) failed: ") +
                                     SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
#if defined(_WIN32)
    return impl_->EnableWin32CustomChrome();
#else
    return impl_->EnableSdlCustomChrome();
#endif
}

auto Window::SetHitTestProvider(WindowHitTestProvider provider) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto liveValidation = impl_->ValidateLive("SetHitTestProvider");
    if (liveValidation.IsErr()) {
        return liveValidation;
    }
    auto validation = ValidateHitTestProvider(provider);
    if (validation.IsErr()) {
        return validation;
    }
    if (impl_->chromeMode_ != WindowChromeMode::CustomEditorChrome) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetHitTestProvider requires CustomEditorChrome mode",
                                 duct::ErrorSubsystem::Platform);
    }
    impl_->hitTestProvider_ = std::move(provider);
#if defined(_WIN32)
    auto frame = impl_->ApplyDwmCustomFrame();
    if (frame.IsErr()) {
        return frame;
    }
#endif
    return Result<void>::Ok();
}

auto Window::ClearHitTestProvider() -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("ClearHitTestProvider");
    if (validation.IsErr()) {
        return validation;
    }
    impl_->hitTestProvider_.reset();
#if defined(_WIN32)
    if (impl_->chromeMode_ == WindowChromeMode::CustomEditorChrome) {
        auto frame = impl_->ApplyDwmCustomFrame();
        if (frame.IsErr()) {
            return frame;
        }
    }
#endif
    return Result<void>::Ok();
}

auto Window::Minimize() -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("Minimize");
    if (validation.IsErr()) {
        return validation;
    }
#if !defined(_WIN32)
    auto transition = impl_->PushNonInteractiveResizeTransition();
    if (transition.IsErr()) {
        return transition;
    }
#endif
    if (!SDL_MinimizeWindow(impl_->window_)) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL_MinimizeWindow failed: ") + SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

auto Window::MaximizeOrRestore() -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("MaximizeOrRestore");
    if (validation.IsErr()) {
        return validation;
    }
#if defined(_WIN32)
    if (impl_->chromeMode_ == WindowChromeMode::CustomEditorChrome) {
        return impl_->MaximizeOrRestoreWin32CustomChrome();
    }
#else
    auto transition = impl_->PushNonInteractiveResizeTransition();
    if (transition.IsErr()) {
        return transition;
    }
#endif
    const bool maximized = (SDL_GetWindowFlags(impl_->window_) & SDL_WINDOW_MAXIMIZED) != 0;
    const bool result =
        maximized ? SDL_RestoreWindow(impl_->window_) : SDL_MaximizeWindow(impl_->window_);
    if (!result) {
        return Result<void>::Err(
            ErrorCode::PlatformFailure,
            std::string(maximized ? "SDL_RestoreWindow failed: " : "SDL_MaximizeWindow failed: ") +
                SDL_GetError(),
            duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

auto Window::RequestClose() -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("RequestClose");
    if (validation.IsErr()) {
        return validation;
    }
#if defined(_WIN32)
    if (impl_->hwnd_ != nullptr || impl_->chromeMode_ == WindowChromeMode::CustomEditorChrome) {
        if (impl_->hwnd_ == nullptr) {
            auto hwndResult = win32::ResolveWindowHwnd(impl_->window_);
            if (hwndResult.IsErr()) {
                return Result<void>::Err(std::move(hwndResult).TakeError());
            }
            impl_->hwnd_ = hwndResult.Unwrap();
        }
        if (!PostMessageW(impl_->hwnd_, WM_CLOSE, 0, 0)) {
            const DWORD nativeCode = GetLastError();
            return Result<void>::Err(win32::MakeWin32Error("PostMessageW", nativeCode));
        }
        return Result<void>::Ok();
    }
#endif
    const SDL_WindowID windowId = SDL_GetWindowID(impl_->window_);
    if (windowId == 0) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL_GetWindowID failed: ") + SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }

    SDL_Event event{};
    event.window.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    event.window.windowID = windowId;
    if (!SDL_PushEvent(&event)) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL_PushEvent close request failed: ") +
                                     SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

auto Window::IsMaximized() const -> Result<bool> {
    if (!impl_) {
        return Result<bool>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("IsMaximized");
    if (validation.IsErr()) {
        return Result<bool>::Err(std::move(validation).TakeError());
    }
#if defined(_WIN32)
    if (impl_->chromeMode_ == WindowChromeMode::CustomEditorChrome) {
        return Result<bool>::Ok(impl_->IsWin32CustomChromeMaximized());
    }
#endif
    return Result<bool>::Ok((SDL_GetWindowFlags(impl_->window_) & SDL_WINDOW_MAXIMIZED) != 0);
}

auto Window::GetPlacement() const -> Result<WindowPlacement> {
    if (!impl_) {
        return Result<WindowPlacement>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                            duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("GetPlacement");
    if (validation.IsErr()) {
        return Result<WindowPlacement>::Err(std::move(validation).TakeError());
    }
#if defined(_WIN32)
    if (impl_->chromeMode_ == WindowChromeMode::CustomEditorChrome) {
        return impl_->GetWin32CustomChromePlacement();
    }
#endif
    int x = 0;
    int y = 0;
    if (!SDL_GetWindowPosition(impl_->window_, &x, &y)) {
        return Result<WindowPlacement>::Err(ErrorCode::PlatformFailure,
                                            std::string("SDL_GetWindowPosition failed: ") +
                                                SDL_GetError(),
                                            duct::ErrorSubsystem::Platform);
    }
    int width = 0;
    int height = 0;
    if (!SDL_GetWindowSize(impl_->window_, &width, &height)) {
        return Result<WindowPlacement>::Err(
            ErrorCode::PlatformFailure, std::string("SDL_GetWindowSize failed: ") + SDL_GetError(),
            duct::ErrorSubsystem::Platform);
    }
    bool maximized = (SDL_GetWindowFlags(impl_->window_) & SDL_WINDOW_MAXIMIZED) != 0;
#if defined(_WIN32)
    if (impl_->chromeMode_ == WindowChromeMode::CustomEditorChrome) {
        maximized = impl_->IsWin32CustomChromeMaximized();
    }
#endif
    return Result<WindowPlacement>::Ok(WindowPlacement{
        .x = x,
        .y = y,
        .width = static_cast<std::uint32_t>(width),
        .height = static_cast<std::uint32_t>(height),
        .maximized = maximized,
    });
}

auto Window::SetPlacement(const WindowPlacement& placement) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("SetPlacement");
    if (validation.IsErr()) {
        return validation;
    }
    if (placement.width == 0 || placement.height == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Window placement width and height must be non-zero",
                                 duct::ErrorSubsystem::Platform);
    }

#if defined(_WIN32)
    if (impl_->chromeMode_ == WindowChromeMode::CustomEditorChrome) {
        return impl_->SetWin32CustomChromePlacement(placement);
    }
#else
    auto transition = impl_->PushNonInteractiveResizeTransition();
    if (transition.IsErr()) {
        return transition;
    }
#endif

    if ((SDL_GetWindowFlags(impl_->window_) & SDL_WINDOW_MAXIMIZED) != 0) {
        if (!SDL_RestoreWindow(impl_->window_)) {
            return Result<void>::Err(ErrorCode::PlatformFailure,
                                     std::string("SDL_RestoreWindow failed: ") + SDL_GetError(),
                                     duct::ErrorSubsystem::Platform);
        }
    }
    if (!SDL_SetWindowPosition(impl_->window_, placement.x, placement.y)) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL_SetWindowPosition failed: ") + SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
    if (!SDL_SetWindowSize(impl_->window_, static_cast<int>(placement.width),
                           static_cast<int>(placement.height))) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL_SetWindowSize failed: ") + SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
    if (placement.maximized && !SDL_MaximizeWindow(impl_->window_)) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL_MaximizeWindow failed: ") + SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

auto Window::SetSizeConstraints(const WindowSizeConstraints& constraints) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto liveValidation = impl_->ValidateLive("SetSizeConstraints");
    if (liveValidation.IsErr()) {
        return liveValidation;
    }
    auto validation = ValidateSizeConstraints(constraints);
    if (validation.IsErr()) {
        return validation;
    }
    if (impl_->sizeConstraintsApplied_ && constraints == impl_->sizeConstraints_) {
        return Result<void>::Ok();
    }
#if !defined(_WIN32)
    auto transition = impl_->PushNonInteractiveResizeTransition();
    if (transition.IsErr()) {
        return transition;
    }
#endif
    if (!SDL_SetWindowMinimumSize(impl_->window_, static_cast<int>(constraints.minimumWidth),
                                  static_cast<int>(constraints.minimumHeight))) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL_SetWindowMinimumSize failed: ") + SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
    impl_->sizeConstraints_ = constraints;
    impl_->sizeConstraintsApplied_ = true;
#if defined(_WIN32)
    if (impl_->hwnd_ != nullptr) {
        SetWindowPos(impl_->hwnd_, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        impl_->NormalizeWin32CustomChromePlacement();
    }
#endif
    return Result<void>::Ok();
}

auto Window::GetChromeCapabilities() const -> Result<WindowChromeCapabilities> {
    if (!impl_) {
        return Result<WindowChromeCapabilities>::Err(
            ErrorCode::NotInitialized, "Window is not initialized", duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("GetChromeCapabilities");
    if (validation.IsErr()) {
        return Result<WindowChromeCapabilities>::Err(std::move(validation).TakeError());
    }
    WindowChromeCapabilities capabilities = impl_->chromeCapabilities_;
    capabilities.nativeHandleAvailable = true;
    if (capabilities.videoDriver.empty()) {
        capabilities.videoDriver = CurrentVideoDriverName();
    }
#if defined(_WIN32)
    if (impl_->hwnd_ != nullptr) {
        capabilities.nativeHandleAvailable = true;
        capabilities.stylePreserved =
            capabilities.stylePreserved || win32::RequiredOverlappedStylePresent(impl_->hwnd_);
    }
#endif
    if (capabilities.diagnostic.empty()) {
        capabilities.diagnostic = "Native decorated SDL3 window";
    }
    return Result<WindowChromeCapabilities>::Ok(std::move(capabilities));
}

auto Window::SetTextInputEnabled(bool enabled) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("SetTextInputEnabled");
    if (validation.IsErr()) {
        return validation;
    }

    if (enabled) {
        if (!SDL_StartTextInput(impl_->window_)) {
            return Result<void>::Err(ErrorCode::PlatformFailure,
                                     std::string("SDL_StartTextInput failed: ") + SDL_GetError(),
                                     duct::ErrorSubsystem::Platform);
        }
    } else {
        if (!SDL_StopTextInput(impl_->window_)) {
            return Result<void>::Err(ErrorCode::PlatformFailure,
                                     std::string("SDL_StopTextInput failed: ") + SDL_GetError(),
                                     duct::ErrorSubsystem::Platform);
        }
    }
    return Result<void>::Ok();
}

auto Window::IsTextInputEnabled() const -> Result<bool> {
    if (!impl_) {
        return Result<bool>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("IsTextInputEnabled");
    if (validation.IsErr()) {
        return Result<bool>::Err(std::move(validation).TakeError());
    }
    return Result<bool>::Ok(SDL_TextInputActive(impl_->window_));
}

auto Window::SetTextInputArea(const TextInputRect& rect, std::int32_t cursorPos) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("SetTextInputArea");
    if (validation.IsErr()) {
        return validation;
    }

    SDL_Rect sdlRect{rect.x, rect.y, rect.width, rect.height};
    if (!SDL_SetTextInputArea(impl_->window_, &sdlRect, cursorPos)) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL_SetTextInputArea failed: ") + SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

auto Window::GetDisplayScale() const -> Result<float> {
    if (!impl_) {
        return Result<float>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                  duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("GetDisplayScale");
    if (validation.IsErr()) {
        return Result<float>::Err(std::move(validation).TakeError());
    }

    const float scale = SDL_GetWindowDisplayScale(impl_->window_);
    if (scale == 0.0f) {
        return Result<float>::Err(ErrorCode::PlatformFailure,
                                  std::string("SDL_GetWindowDisplayScale failed: ") +
                                      SDL_GetError(),
                                  duct::ErrorSubsystem::Platform);
    }
    return Result<float>::Ok(scale);
}

} // namespace duct::platform
