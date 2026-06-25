#include "editor_imgui_frame_scope.h"

#include "engine/platform/window.h"
#include "engine/ui/imgui_backend/imgui_backend.h"

#include <string>

namespace duct::editor {

EditorImGuiFrameScope::EditorImGuiFrameScope(imgui_backend::ImGuiBackend& imgui,
                                             platform::Window& window,
                                             const log::Category& category,
                                             const char* ownerName) noexcept
    : imgui_(imgui), window_(window), category_(category), ownerName_(ownerName) {}

EditorImGuiFrameScope::~EditorImGuiFrameScope() {
    if (!active_) {
        return;
    }

    auto endResult = imgui_.EndFrame(window_);
    if (endResult.IsErr()) {
        const std::string message{endResult.GetMessage()};
        DUCT_LOG_WARN(category_, "%s ImGui frame auto-close failed after early return: %s",
                      ownerName_, message.c_str());
    }
}

auto EditorImGuiFrameScope::End() -> Result<void> {
    active_ = false;
    return imgui_.EndFrame(window_);
}

} // namespace duct::editor
