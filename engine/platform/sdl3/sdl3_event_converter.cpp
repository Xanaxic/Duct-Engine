#include "sdl3_event_converter.h"
#include "engine/platform/event.h"

#include <SDL3/SDL.h>

#include <cmath>
#include <cstring>
#include <string>

namespace duct::platform::sdl3 {

namespace {

[[nodiscard]] auto ConvertKeyModifiers(SDL_Keymod mods) noexcept -> KeyModifierFlags {
    KeyModifierFlags flags{};
    if ((mods & SDL_KMOD_CTRL) != 0) {
        flags = flags | KeyModifier::Ctrl;
    }
    if ((mods & SDL_KMOD_SHIFT) != 0) {
        flags = flags | KeyModifier::Shift;
    }
    if ((mods & SDL_KMOD_ALT) != 0) {
        flags = flags | KeyModifier::Alt;
    }
    if ((mods & SDL_KMOD_GUI) != 0) {
        flags = flags | KeyModifier::Gui;
    }
    return flags;
}

[[nodiscard]] auto PopulatePointerPosition(float localX, float localY,
                                           const SdlEventWindowContext& windowContext,
                                           PointerEventPositionData& outPosition) -> Result<void> {
    if (windowContext.relativePointerActive) {
        // Relative mode confines the OS cursor and keeps reporting motion past the edges; the
        // absolute coordinates SDL still fills in describe the confinement, not the user's intent.
        // Reporting no position is the truthful answer, and every downstream consumer already
        // guards on hasLocal / hasDesktop.
        return Result<void>::Ok();
    }
    if (!std::isfinite(localX) || !std::isfinite(localY)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SDL pointer event contains a non-finite local position",
                                 duct::ErrorSubsystem::Platform);
    }

    outPosition.local = WindowLocalLogicalPosition{.x = localX, .y = localY};
    outPosition.hasLocal = true;
    if (!windowContext.desktopLogicalOrigin.has_value()) {
        return Result<void>::Ok();
    }

    const auto origin = *windowContext.desktopLogicalOrigin;
    const float desktopX = static_cast<float>(origin.x) + localX;
    const float desktopY = static_cast<float>(origin.y) + localY;
    if (!std::isfinite(desktopX) || !std::isfinite(desktopY)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SDL pointer event desktop position is not representable",
                                 duct::ErrorSubsystem::Platform);
    }
    outPosition.desktop = DesktopLogicalPosition{.x = desktopX, .y = desktopY};
    outPosition.hasDesktop = true;
    return Result<void>::Ok();
}

// ---------------------------------------------------------------------------
// UTF-8 helpers
// ---------------------------------------------------------------------------

// Returns the number of bytes in the first UTF-8 code point starting at *p,
// or 0 if the byte sequence is invalid / nul-terminated with 0 length.
// The function never reads past the given length.
static std::uint8_t Utf8CodePointBytes(const char* p, std::size_t remaining) {
    if (remaining == 0)
        return 0;

    const auto byte = static_cast<std::uint8_t>(*p);

    if (byte == 0)
        return 0; // NUL terminator

    if ((byte & 0x80u) == 0)
        return 1; // 0xxxxxxx — ASCII

    if ((byte & 0xE0u) == 0xC0u) { // 110xxxxx — 2-byte
        if (remaining < 2)
            return 0; // truncated
        return 2;
    }
    if ((byte & 0xF0u) == 0xE0u) { // 1110xxxx — 3-byte
        if (remaining < 3)
            return 0;
        return 3;
    }
    if ((byte & 0xF8u) == 0xF0u) { // 11110xxx — 4-byte
        if (remaining < 4)
            return 0;
        return 4;
    }

    // Continuation byte or invalid — treat as one byte so we always advance.
    return 1;
}

// ---------------------------------------------------------------------------
// TextInput conversion
// ---------------------------------------------------------------------------

// Split sdlText (NUL-terminated UTF-8) across one or more TextInput events,
// each fitting within TextInputData::kMaxUtf8Bytes bytes, never splitting a
// code point.  Returns Err if the text is empty after NUL-stripping (not an
// error per se — just produces zero events) or if a code point exceeds the
// buffer size (cannot be represented, which is an error).
static auto AppendTextInputEvents(const char* sdlText, WindowId windowId,
                                  std::vector<Event>& outEvents) -> Result<void> {
    if (!sdlText)
        return Result<void>::Ok(); // nothing to do

    const std::size_t totalLen = std::strlen(sdlText);
    if (totalLen == 0)
        return Result<void>::Ok();

    constexpr auto kBuf = static_cast<std::size_t>(TextInputData::kMaxUtf8Bytes);

    std::size_t pos = 0;
    while (pos < totalLen) {
        // Build one TextInput event covering as many complete code points as fit.
        Event ev{};
        ev.type = EventType::TextInput;
        ev.windowId = windowId;

        std::size_t filled = 0;
        while (pos < totalLen) {
            const std::size_t remaining = totalLen - pos;
            const std::uint8_t cpLen = Utf8CodePointBytes(sdlText + pos, remaining);

            if (cpLen == 0) {
                // Invalid or truncated sequence — skip one byte to stay safe.
                ++pos;
                continue;
            }

            if (filled + static_cast<std::size_t>(cpLen) > kBuf) {
                // This code point would overflow the buffer.  Start a new event.
                if (filled == 0) {
                    // A single code point larger than kBuf — can never fit.
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        "TextInput: a single UTF-8 code point exceeds TextInputData buffer",
                        duct::ErrorSubsystem::Platform);
                }
                break; // flush current event, continue outer loop
            }

            std::memcpy(ev.data.textInput.utf8 + filled, sdlText + pos, cpLen);
            filled += cpLen;
            pos += cpLen;
        }

        if (filled > 0) {
            ev.data.textInput.length = static_cast<std::uint8_t>(filled);
            // utf8 has kMaxUtf8Bytes+1 storage and Event{} zero-initialises it, so
            // the byte at [length] is always '\0' — the buffer stays NUL-terminated
            // even when all kMaxUtf8Bytes payload bytes are filled.
            outEvents.push_back(ev);
        }
    }

    return Result<void>::Ok();
}

} // anonymous namespace

// ---------------------------------------------------------------------------
// Public: ConvertEvent
// ---------------------------------------------------------------------------

namespace {

enum class SdlWindowIdSource : std::uint8_t {
    None,
    Window,
    Key,
    Motion,
    Button,
    Wheel,
    Text,
};

[[nodiscard]] auto WindowIdSourceForEvent(Uint32 type) noexcept -> SdlWindowIdSource {
    switch (type) {
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
    case SDL_EVENT_WINDOW_MOVED:
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
    case SDL_EVENT_WINDOW_FOCUS_LOST:
    case SDL_EVENT_WINDOW_MOUSE_ENTER:
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
    case SDL_EVENT_WINDOW_MAXIMIZED:
    case SDL_EVENT_WINDOW_RESTORED:
    case SDL_EVENT_WINDOW_MINIMIZED:
    case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
    case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
        return SdlWindowIdSource::Window;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        return SdlWindowIdSource::Key;
    case SDL_EVENT_MOUSE_MOTION:
        return SdlWindowIdSource::Motion;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        return SdlWindowIdSource::Button;
    case SDL_EVENT_MOUSE_WHEEL:
        return SdlWindowIdSource::Wheel;
    case SDL_EVENT_TEXT_INPUT:
        return SdlWindowIdSource::Text;
    default:
        return SdlWindowIdSource::None;
    }
}

[[nodiscard]] auto IsWindowTargetedEventType(Uint32 type) noexcept -> bool {
    return WindowIdSourceForEvent(type) != SdlWindowIdSource::None;
}

} // namespace

auto NativeWindowIdForEvent(const SDL_Event& sdlEvent) noexcept -> SDL_WindowID {
    switch (WindowIdSourceForEvent(sdlEvent.type)) {
    case SdlWindowIdSource::Window:
        return sdlEvent.window.windowID;
    case SdlWindowIdSource::Key:
        return sdlEvent.key.windowID;
    case SdlWindowIdSource::Motion:
        return sdlEvent.motion.windowID;
    case SdlWindowIdSource::Button:
        return sdlEvent.button.windowID;
    case SdlWindowIdSource::Wheel:
        return sdlEvent.wheel.windowID;
    case SdlWindowIdSource::Text:
        return sdlEvent.text.windowID;
    case SdlWindowIdSource::None:
        return 0;
    }
    return 0;
}

auto IsUnownedPointerEvent(const SDL_Event& sdlEvent) noexcept -> bool {
    const auto source = WindowIdSourceForEvent(sdlEvent.type);
    const bool pointerSource = source == SdlWindowIdSource::Motion ||
                               source == SdlWindowIdSource::Button ||
                               source == SdlWindowIdSource::Wheel;
    return pointerSource && NativeWindowIdForEvent(sdlEvent) == 0;
}

auto SdlEventTypeName(Uint32 type) noexcept -> const char* {
    switch (type) {
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        return "window-close-requested";
    case SDL_EVENT_WINDOW_MOVED:
        return "window-moved";
    case SDL_EVENT_WINDOW_RESIZED:
        return "window-resized";
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        return "window-pixel-size-changed";
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
        return "window-focus-gained";
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        return "window-focus-lost";
    case SDL_EVENT_MOUSE_MOTION:
        return "mouse-motion";
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        return "mouse-button-down";
    case SDL_EVENT_MOUSE_BUTTON_UP:
        return "mouse-button-up";
    case SDL_EVENT_MOUSE_WHEEL:
        return "mouse-wheel";
    case SDL_EVENT_KEY_DOWN:
        return "key-down";
    case SDL_EVENT_KEY_UP:
        return "key-up";
    case SDL_EVENT_TEXT_INPUT:
        return "text-input";
    default:
        return "other";
    }
}

auto ConvertEvent(const SDL_Event& sdlEvent, const SdlEventWindowContext& windowContext,
                  std::vector<Event>& outEvents) -> Result<void> {
    const SDL_WindowID eventNativeId = NativeWindowIdForEvent(sdlEvent);
    if (IsWindowTargetedEventType(sdlEvent.type) &&
        (eventNativeId == 0 || !windowContext.id.IsValid() ||
         windowContext.nativeId != eventNativeId)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SDL targeted event does not match its resolved window context: " +
                                     std::string(SdlEventTypeName(sdlEvent.type)),
                                 duct::ErrorSubsystem::Platform);
    }

    switch (sdlEvent.type) {
    case SDL_EVENT_QUIT: {
        Event ev{};
        ev.type = EventType::Quit;
        outEvents.push_back(ev);
        return Result<void>::Ok();
    }

    case SDL_EVENT_WINDOW_CLOSE_REQUESTED: {
        Event ev{};
        ev.type = EventType::WindowClose;
        ev.windowId = windowContext.id;
        outEvents.push_back(ev);
        return Result<void>::Ok();
    }

    case SDL_EVENT_WINDOW_MOVED: {
        Event ev{};
        ev.type = EventType::WindowMoved;
        ev.windowId = windowContext.id;
        ev.data.windowMoved = WindowLogicalPosition{
            .x = static_cast<std::int32_t>(sdlEvent.window.data1),
            .y = static_cast<std::int32_t>(sdlEvent.window.data2),
        };
        outEvents.push_back(ev);
        return Result<void>::Ok();
    }

    case SDL_EVENT_WINDOW_RESIZED: {
        Event ev{};
        ev.type = EventType::WindowResize;
        ev.windowId = windowContext.id;
        ev.data.windowResize.width = static_cast<std::uint32_t>(sdlEvent.window.data1);
        ev.data.windowResize.height = static_cast<std::uint32_t>(sdlEvent.window.data2);
        outEvents.push_back(ev);
        return Result<void>::Ok();
    }

    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: {
        Event ev{};
        ev.type = EventType::WindowFramebufferResize;
        ev.windowId = windowContext.id;
        ev.data.windowFramebufferResize.width = static_cast<std::uint32_t>(sdlEvent.window.data1);
        ev.data.windowFramebufferResize.height = static_cast<std::uint32_t>(sdlEvent.window.data2);
        outEvents.push_back(ev);
        return Result<void>::Ok();
    }

    case SDL_EVENT_WINDOW_FOCUS_GAINED: {
        Event ev{};
        ev.type = EventType::WindowFocus;
        ev.windowId = windowContext.id;
        ev.data.windowFocus.gained = true;
        outEvents.push_back(ev);
        return Result<void>::Ok();
    }

    case SDL_EVENT_WINDOW_FOCUS_LOST: {
        Event ev{};
        ev.type = EventType::WindowFocus;
        ev.windowId = windowContext.id;
        ev.data.windowFocus.gained = false;
        outEvents.push_back(ev);
        return Result<void>::Ok();
    }

    case SDL_EVENT_WINDOW_MOUSE_ENTER: {
        Event ev{};
        ev.type = EventType::WindowPointerEnter;
        ev.windowId = windowContext.id;
        outEvents.push_back(ev);
        return Result<void>::Ok();
    }

    case SDL_EVENT_WINDOW_MOUSE_LEAVE: {
        Event ev{};
        ev.type = EventType::WindowPointerLeave;
        ev.windowId = windowContext.id;
        outEvents.push_back(ev);
        return Result<void>::Ok();
    }

    case SDL_EVENT_WINDOW_MINIMIZED: {
        Event ev{};
        ev.type = EventType::WindowMinimized;
        ev.windowId = windowContext.id;
        outEvents.push_back(ev);
        return Result<void>::Ok();
    }

    case SDL_EVENT_WINDOW_RESTORED: {
        Event ev{};
        ev.type = EventType::WindowRestored;
        ev.windowId = windowContext.id;
        outEvents.push_back(ev);
        return Result<void>::Ok();
    }

    case SDL_EVENT_KEY_DOWN: {
        Event ev{};
        ev.type = EventType::KeyDown;
        ev.windowId = windowContext.id;
        ev.data.key.key = sdlEvent.key.key;
        ev.data.key.modifiers = ConvertKeyModifiers(sdlEvent.key.mod);
        ev.data.key.mods = sdlEvent.key.mod;
        ev.data.key.repeat = sdlEvent.key.repeat;
        outEvents.push_back(ev);
        return Result<void>::Ok();
    }

    case SDL_EVENT_KEY_UP: {
        Event ev{};
        ev.type = EventType::KeyUp;
        ev.windowId = windowContext.id;
        ev.data.key.key = sdlEvent.key.key;
        ev.data.key.modifiers = ConvertKeyModifiers(sdlEvent.key.mod);
        ev.data.key.mods = sdlEvent.key.mod;
        ev.data.key.repeat = false;
        outEvents.push_back(ev);
        return Result<void>::Ok();
    }

    case SDL_EVENT_MOUSE_MOTION: {
        Event ev{};
        ev.type = EventType::MouseMove;
        ev.windowId = windowContext.id;
        auto positionResult = PopulatePointerPosition(sdlEvent.motion.x, sdlEvent.motion.y,
                                                      windowContext, ev.data.mouseMove.position);
        if (positionResult.IsErr()) {
            return positionResult;
        }
        ev.data.mouseMove.dx = sdlEvent.motion.xrel;
        ev.data.mouseMove.dy = sdlEvent.motion.yrel;
        outEvents.push_back(ev);
        return Result<void>::Ok();
    }

    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
        Event ev{};
        ev.type = EventType::MouseButtonDown;
        ev.windowId = windowContext.id;
        ev.data.mouseButton.button = sdlEvent.button.button;
        auto positionResult = PopulatePointerPosition(sdlEvent.button.x, sdlEvent.button.y,
                                                      windowContext, ev.data.mouseButton.position);
        if (positionResult.IsErr()) {
            return positionResult;
        }
        outEvents.push_back(ev);
        return Result<void>::Ok();
    }

    case SDL_EVENT_MOUSE_BUTTON_UP: {
        Event ev{};
        ev.type = EventType::MouseButtonUp;
        ev.windowId = windowContext.id;
        ev.data.mouseButton.button = sdlEvent.button.button;
        auto positionResult = PopulatePointerPosition(sdlEvent.button.x, sdlEvent.button.y,
                                                      windowContext, ev.data.mouseButton.position);
        if (positionResult.IsErr()) {
            return positionResult;
        }
        outEvents.push_back(ev);
        return Result<void>::Ok();
    }

    case SDL_EVENT_MOUSE_WHEEL: {
        Event ev{};
        ev.type = EventType::MouseWheel;
        ev.windowId = windowContext.id;
        auto positionResult =
            PopulatePointerPosition(sdlEvent.wheel.mouse_x, sdlEvent.wheel.mouse_y, windowContext,
                                    ev.data.mouseWheel.position);
        if (positionResult.IsErr()) {
            return positionResult;
        }
        ev.data.mouseWheel.dx = sdlEvent.wheel.x;
        ev.data.mouseWheel.dy = sdlEvent.wheel.y;
        outEvents.push_back(ev);
        return Result<void>::Ok();
    }

    case SDL_EVENT_TEXT_INPUT:
        // May produce multiple TextInput events if the text is long.
        return AppendTextInputEvents(sdlEvent.text.text, windowContext.id, outEvents);

    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED: {
        // SDL does not embed the new scale value directly in the window event
        // data fields — we query it explicitly.
        const float scale = windowContext.window != nullptr
                                ? SDL_GetWindowDisplayScale(windowContext.window)
                                : 0.0f;

        // A scale of 0.0f means SDL could not determine the value; treat as error
        // so callers can handle it explicitly rather than silently using 1.0.
        if (scale == 0.0f) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "WindowDisplayScaleChanged: SDL_GetWindowDisplayScale returned 0.0",
                duct::ErrorSubsystem::Platform);
        }

        Event ev{};
        ev.type = EventType::WindowDisplayScaleChanged;
        ev.windowId = windowContext.id;
        ev.data.windowDisplayScale.scale = scale;
        outEvents.push_back(ev);
        return Result<void>::Ok();
    }

    default:
        // Unsupported SDL event type — produce zero output events (not an error).
        return Result<void>::Ok();
    }
}

} // namespace duct::platform::sdl3
