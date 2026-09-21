#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/event.h"

#include <cstdint>
#include <functional>

namespace duct::imgui_backend {

// A source event, retained until native NewFrame has actually processed its input.
// Sequence numbers are process-local and never enter persisted editor state.
struct InputEvent {
    std::uint64_t sequence = 0;
    platform::Event event{};
    bool textEditing = false;
    bool keyboardClaimed = false;
    bool popupOpen = false;
    bool primaryWindowFocused = false;
    // Application focus at delivery, distinct from the source window's focus transition.
    bool applicationFocused = true;
    bool productConsumed = false;
};

enum class InputDelivery { Native, Handled, Deferred };
// Invoked only when earlier input batches have completed. The handler may consume an event
// before native delivery, while its receipt retains the source sequence and window.
using InputEventHandler = std::function<Result<InputDelivery>(const InputEvent&)>;

} // namespace duct::imgui_backend
