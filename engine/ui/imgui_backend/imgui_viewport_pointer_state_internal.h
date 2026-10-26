#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/display.h"
#include "engine/platform/window_id.h"

#include <optional>

namespace duct::platform {
class Window;
} // namespace duct::platform

namespace duct::imgui_backend {

class ImGuiBackend;
class ImGuiPlatformInput;
class ImGuiViewportBackend;

namespace detail {

// Internal test seam for the production contract that applies one physical pointer snapshot to
// ImGui after the platform has sampled its position and focused Window identity.
struct ImGuiViewportPointerStateAccess final {
    [[nodiscard]] static auto HasPointerInput(const ImGuiBackend& backend) -> bool;
    [[nodiscard]] static auto HasPointerInput(const ImGuiViewportBackend& backend) -> bool;
    [[nodiscard]] static auto
    ApplySampledPointerState(ImGuiViewportBackend& backend, ImGuiPlatformInput& input,
                             platform::Window& primaryWindow,
                             std::optional<platform::DesktopLogicalPosition> position,
                             std::optional<platform::WindowId> hoveredWindow) -> Result<bool>;
};

} // namespace detail
} // namespace duct::imgui_backend
