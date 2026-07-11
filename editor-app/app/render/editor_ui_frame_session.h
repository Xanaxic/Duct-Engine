#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/imgui_backend/imgui_backend.h"
#include "engine/ui/ui_runtime/ui_frame_contract.h"

namespace duct::platform {
class Window;
}

namespace duct::editor {

class EditorUiFrameSession final {
  public:
    EditorUiFrameSession() = default;
    ~EditorUiFrameSession();

    EditorUiFrameSession(const EditorUiFrameSession&) = delete;
    auto operator=(const EditorUiFrameSession&) -> EditorUiFrameSession& = delete;
    EditorUiFrameSession(EditorUiFrameSession&& other) noexcept;
    auto operator=(EditorUiFrameSession&& other) noexcept -> EditorUiFrameSession&;

    [[nodiscard]] static auto Begin(imgui_backend::ImGuiBackend& backend,
                                    platform::Window& window, float deltaSeconds)
        -> Result<EditorUiFrameSession>;

    [[nodiscard]] auto HostToken() const noexcept -> ui_runtime::UiHostFrameToken {
        return hostToken_;
    }
    [[nodiscard]] auto IsActive() const noexcept -> bool { return active_; }

    [[nodiscard]] auto End(ui_runtime::UiSemanticFrameToken semanticToken)
        -> Result<imgui_backend::UiBackendFinalizedFrameToken>;
    [[nodiscard]] auto Abort() -> Result<void>;

  private:
    imgui_backend::ImGuiBackend* backend_ = nullptr;
    platform::Window* window_ = nullptr;
    ui_runtime::UiHostFrameToken hostToken_{};
    bool active_ = false;
};

} // namespace duct::editor
