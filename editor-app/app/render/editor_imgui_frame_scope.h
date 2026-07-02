#pragma once

#include "engine/core/error/result.h"
#include "engine/core/log/log.h"

namespace duct::imgui_backend {
class ImGuiBackend;
} // namespace duct::imgui_backend

namespace duct::platform {
class Window;
} // namespace duct::platform

namespace duct::editor {

class EditorImGuiFrameScope {
  public:
    EditorImGuiFrameScope(imgui_backend::ImGuiBackend& imgui, platform::Window& window,
                          const log::Category& category, const char* ownerName) noexcept;

    EditorImGuiFrameScope(const EditorImGuiFrameScope&) = delete;
    auto operator=(const EditorImGuiFrameScope&) -> EditorImGuiFrameScope& = delete;

    ~EditorImGuiFrameScope();

    [[nodiscard]] auto End() -> Result<void>;

  private:
    imgui_backend::ImGuiBackend& imgui_;
    platform::Window& window_;
    const log::Category& category_;
    const char* ownerName_ = "Editor";
    bool active_ = true;
};

} // namespace duct::editor
