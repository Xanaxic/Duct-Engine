#include "engine/platform/sdl3/window_sdl3_internal.h"

#include "engine/platform/sdl3/pointer_routing_sdl3_internal.h"

#include <SDL3/SDL.h>

#include <array>
#include <string>

namespace duct::platform {

namespace {

constexpr std::array<SDL_SystemCursor, sdl3::kCursorShapeCount> kSdlSystemCursors = {
    SDL_SYSTEM_CURSOR_DEFAULT,     // Arrow
    SDL_SYSTEM_CURSOR_TEXT,        // TextInput
    SDL_SYSTEM_CURSOR_CROSSHAIR,   // Crosshair
    SDL_SYSTEM_CURSOR_MOVE,        // ResizeAll
    SDL_SYSTEM_CURSOR_NS_RESIZE,   // ResizeNS
    SDL_SYSTEM_CURSOR_EW_RESIZE,   // ResizeEW
    SDL_SYSTEM_CURSOR_NESW_RESIZE, // ResizeNESW
    SDL_SYSTEM_CURSOR_NWSE_RESIZE, // ResizeNWSE
    SDL_SYSTEM_CURSOR_POINTER,     // Hand
    SDL_SYSTEM_CURSOR_WAIT,        // Wait
    SDL_SYSTEM_CURSOR_PROGRESS,    // Progress
    SDL_SYSTEM_CURSOR_NOT_ALLOWED, // NotAllowed
};
static_assert(kSdlSystemCursors.size() == sdl3::kCursorShapeCount);

[[nodiscard]] auto CursorShapeIndex(CursorShape shape) -> Result<std::size_t> {
    const std::size_t index = static_cast<std::size_t>(shape);
    if (index < sdl3::kCursorShapeCount) {
        return Result<std::size_t>::Ok(index);
    }
    return Result<std::size_t>::Err(ErrorCode::InvalidData, "Invalid cursor shape",
                                    duct::ErrorSubsystem::Platform);
}

[[nodiscard]] auto ToSdlSystemCursor(CursorShape shape) -> Result<SDL_SystemCursor> {
    auto indexResult = CursorShapeIndex(shape);
    if (indexResult.IsErr()) {
        return Result<SDL_SystemCursor>::Err(std::move(indexResult).TakeError());
    }
    return Result<SDL_SystemCursor>::Ok(kSdlSystemCursors[indexResult.Unwrap()]);
}

} // namespace

auto Window::SetCursorShape(CursorShape shape) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("SetCursorShape");
    if (validation.IsErr()) {
        return validation;
    }

    auto indexResult = CursorShapeIndex(shape);
    if (indexResult.IsErr()) {
        return Result<void>::Err(std::move(indexResult).TakeError());
    }
    const std::size_t index = indexResult.Unwrap();

    if (impl_->currentCursorShape_ == shape) {
        return Result<void>::Ok();
    }

    SDL_Cursor* cursor = impl_->cursors_[index];
    if (cursor == nullptr) {
        auto sdlCursorResult = ToSdlSystemCursor(shape);
        if (sdlCursorResult.IsErr()) {
            return Result<void>::Err(std::move(sdlCursorResult).TakeError());
        }
        cursor = SDL_CreateSystemCursor(sdlCursorResult.Unwrap());
        if (cursor == nullptr) {
            return Result<void>::Err(ErrorCode::PlatformFailure,
                                     std::string("SDL_CreateSystemCursor failed: ") +
                                         SDL_GetError(),
                                     duct::ErrorSubsystem::Platform);
        }
        impl_->cursors_[index] = cursor;
    }

    if (!SDL_SetCursor(cursor)) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string("SDL_SetCursor failed: ") + SDL_GetError(),
                                 duct::ErrorSubsystem::Platform);
    }
    impl_->currentCursorShape_ = shape;
    return Result<void>::Ok();
}

auto Window::SetCursorVisible(bool visible) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("SetCursorVisible");
    if (validation.IsErr()) {
        return validation;
    }

    if (impl_->cursorVisible_ == visible) {
        return Result<void>::Ok();
    }

    const bool result = visible ? SDL_ShowCursor() : SDL_HideCursor();
    if (!result) {
        return Result<void>::Err(
            ErrorCode::PlatformFailure,
            std::string(visible ? "SDL_ShowCursor failed: " : "SDL_HideCursor failed: ") +
                SDL_GetError(),
            duct::ErrorSubsystem::Platform);
    }
    impl_->cursorVisible_ = visible;
    return Result<void>::Ok();
}

auto Window::SetRelativePointerMode(WindowRelativePointerMode mode) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("SetRelativePointerMode");
    if (validation.IsErr()) {
        return validation;
    }
    detail::SdlRelativePointerController* controller =
        impl_->platformLifetime_ ? impl_->platformLifetime_->relativePointer : nullptr;
    if (controller == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Relative pointer mode requires a live Platform owner",
                                 duct::ErrorSubsystem::Platform);
    }

    switch (mode) {
    case WindowRelativePointerMode::Relative:
        return controller->Begin(impl_->id_, impl_->window_);
    case WindowRelativePointerMode::Absolute:
        return controller->ReleaseIfOwned(impl_->id_);
    }
    return Result<void>::Err(ErrorCode::InvalidData, "Unknown relative pointer mode",
                             duct::ErrorSubsystem::Platform);
}

auto Window::IsRelativePointerModeActive() const -> Result<bool> {
    if (!impl_) {
        return Result<bool>::Err(ErrorCode::NotInitialized, "Window is not initialized",
                                 duct::ErrorSubsystem::Platform);
    }
    auto validation = impl_->ValidateLive("IsRelativePointerModeActive");
    if (validation.IsErr()) {
        return Result<bool>::Err(std::move(validation).TakeError());
    }
    const detail::SdlRelativePointerController* controller =
        impl_->platformLifetime_ ? impl_->platformLifetime_->relativePointer : nullptr;
    if (controller == nullptr) {
        return Result<bool>::Err(ErrorCode::InvalidState,
                                 "Relative pointer mode requires a live Platform owner",
                                 duct::ErrorSubsystem::Platform);
    }
    return Result<bool>::Ok(controller->IsActiveFor(impl_->id_));
}

} // namespace duct::platform
