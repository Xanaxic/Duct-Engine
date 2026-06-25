#pragma once

#include "engine/core/error/result.h"

#include <cstdint>
#include <optional>

namespace duct::platform {
enum class CursorShape : std::uint8_t;
} // namespace duct::platform

namespace duct::imgui_backend::detail {

struct PlatformCursorRequest {
    bool visible = true;
    std::optional<platform::CursorShape> shape;
};
using OptionalPlatformCursorRequest = std::optional<PlatformCursorRequest>;

// Internal cursor-mapping seam for unit tests. Product code should drive cursor
// changes through ImGuiPlatformInput::UpdateMouseCursor().
[[nodiscard]] auto BuildCursorRequest(int imguiMouseCursor, bool mouseDrawCursor,
                                      bool noMouseCursorChange)
    -> Result<OptionalPlatformCursorRequest>;

} // namespace duct::imgui_backend::detail
