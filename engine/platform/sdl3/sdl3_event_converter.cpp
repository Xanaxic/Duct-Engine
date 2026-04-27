#include "sdl3_event_converter.h"
#include "engine/platform/event.h"

#include <SDL3/SDL.h>

namespace duct {
namespace platform {
namespace sdl3 {

bool ConvertEvent(const SDL_Event& sdlEvent, Event& outEvent) {
    switch (sdlEvent.type) {
    case SDL_EVENT_QUIT:
        outEvent.type = EventType::Quit;
        outEvent.windowId = 0;
        return true;

    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        outEvent.type = EventType::WindowClose;
        outEvent.windowId = sdlEvent.window.windowID;
        return true;

    case SDL_EVENT_WINDOW_RESIZED:
        outEvent.type = EventType::WindowResize;
        outEvent.windowId = sdlEvent.window.windowID;
        outEvent.data.windowResize.width =
            static_cast<std::uint32_t>(sdlEvent.window.data1);
        outEvent.data.windowResize.height =
            static_cast<std::uint32_t>(sdlEvent.window.data2);
        return true;

    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        outEvent.type = EventType::WindowFramebufferResize;
        outEvent.windowId = sdlEvent.window.windowID;
        outEvent.data.windowFramebufferResize.width =
            static_cast<std::uint32_t>(sdlEvent.window.data1);
        outEvent.data.windowFramebufferResize.height =
            static_cast<std::uint32_t>(sdlEvent.window.data2);
        return true;

    case SDL_EVENT_WINDOW_FOCUS_GAINED:
        outEvent.type = EventType::WindowFocus;
        outEvent.windowId = sdlEvent.window.windowID;
        outEvent.data.windowFocus.gained = true;
        return true;

    case SDL_EVENT_WINDOW_FOCUS_LOST:
        outEvent.type = EventType::WindowFocus;
        outEvent.windowId = sdlEvent.window.windowID;
        outEvent.data.windowFocus.gained = false;
        return true;

    case SDL_EVENT_KEY_DOWN:
        outEvent.type = EventType::KeyDown;
        outEvent.windowId = sdlEvent.key.windowID;
        outEvent.data.key.key = sdlEvent.key.key;
        outEvent.data.key.mods = sdlEvent.key.mod;
        outEvent.data.key.repeat = sdlEvent.key.repeat;
        return true;

    case SDL_EVENT_KEY_UP:
        outEvent.type = EventType::KeyUp;
        outEvent.windowId = sdlEvent.key.windowID;
        outEvent.data.key.key = sdlEvent.key.key;
        outEvent.data.key.mods = sdlEvent.key.mod;
        outEvent.data.key.repeat = false;
        return true;

    case SDL_EVENT_MOUSE_MOTION:
        outEvent.type = EventType::MouseMove;
        outEvent.windowId = sdlEvent.motion.windowID;
        outEvent.data.mouseMove.x = sdlEvent.motion.x;
        outEvent.data.mouseMove.y = sdlEvent.motion.y;
        outEvent.data.mouseMove.dx = sdlEvent.motion.xrel;
        outEvent.data.mouseMove.dy = sdlEvent.motion.yrel;
        return true;

    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        outEvent.type = EventType::MouseButtonDown;
        outEvent.windowId = sdlEvent.button.windowID;
        outEvent.data.mouseButton.button = sdlEvent.button.button;
        return true;

    case SDL_EVENT_MOUSE_BUTTON_UP:
        outEvent.type = EventType::MouseButtonUp;
        outEvent.windowId = sdlEvent.button.windowID;
        outEvent.data.mouseButton.button = sdlEvent.button.button;
        return true;

    case SDL_EVENT_MOUSE_WHEEL:
        outEvent.type = EventType::MouseWheel;
        outEvent.windowId = sdlEvent.wheel.windowID;
        outEvent.data.mouseWheel.dx = sdlEvent.wheel.x;
        outEvent.data.mouseWheel.dy = sdlEvent.wheel.y;
        return true;

    default:
        return false;
    }
}

} // namespace sdl3
} // namespace platform
} // namespace duct
