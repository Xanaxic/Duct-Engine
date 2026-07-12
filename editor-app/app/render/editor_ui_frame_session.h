#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/imgui_backend/imgui_backend.h"
#include "engine/ui/ui_runtime/ui_frame_contract.h"
#include "engine/ui/ui_runtime/ui_runtime.h"

#include <functional>
#include <optional>

namespace duct::platform {
class Window;
}

namespace duct::dgui {
class DguiRuntime;
} // namespace duct::dgui

namespace duct::editor {

class EditorProductUiHost;

class EditorUiFrameSession final {
  public:
    EditorUiFrameSession() = default;
    ~EditorUiFrameSession();

    EditorUiFrameSession(const EditorUiFrameSession&) = delete;
    auto operator=(const EditorUiFrameSession&) -> EditorUiFrameSession& = delete;
    EditorUiFrameSession(EditorUiFrameSession&& other) noexcept;
    auto operator=(EditorUiFrameSession&& other) noexcept -> EditorUiFrameSession&;

    [[nodiscard]] auto HostToken() const noexcept -> ui_runtime::UiHostFrameToken {
        return hostToken_;
    }
    [[nodiscard]] auto IsActive() const noexcept -> bool { return active_; }

    [[nodiscard]] auto ActiveDguiFrame() -> Result<std::reference_wrapper<dgui::DguiFrame>>;

  private:
    [[nodiscard]] static auto Begin(EditorProductUiHost& owner, imgui_backend::ImGuiBackend& backend,
                                    platform::Window& window, dgui::DguiRuntime& dguiRuntime,
                                    ui_runtime::EditorUiRuntime& uiRuntime, float deltaSeconds)
        -> Result<EditorUiFrameSession>;
    [[nodiscard]] auto End() -> Result<imgui_backend::UiBackendFinalizedFrameToken>;
    [[nodiscard]] auto Abort() -> Result<void>;
    [[nodiscard]] auto BelongsTo(const EditorProductUiHost& owner) const noexcept -> bool;

    EditorProductUiHost* owner_ = nullptr;
    imgui_backend::ImGuiBackend* backend_ = nullptr;
    platform::Window* window_ = nullptr;
    dgui::DguiRuntime* dguiRuntime_ = nullptr;
    ui_runtime::UiHostFrameToken hostToken_{};
    std::optional<dgui::DguiFrame> dguiFrame_;
    bool active_ = false;

    friend class EditorProductUiHost;
};

} // namespace duct::editor
