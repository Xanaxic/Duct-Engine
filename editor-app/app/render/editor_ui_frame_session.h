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
class Runtime;
} // namespace duct::dgui

namespace duct::editor {

class ProductUiHost;

class UiFrameSession final {
  public:
    UiFrameSession() = default;
    ~UiFrameSession();

    UiFrameSession(const UiFrameSession&) = delete;
    auto operator=(const UiFrameSession&) -> UiFrameSession& = delete;
    UiFrameSession(UiFrameSession&& other) noexcept;
    auto operator=(UiFrameSession&& other) noexcept -> UiFrameSession&;

    [[nodiscard]] auto HostToken() const noexcept -> ui_runtime::HostFrameToken {
        return hostToken_;
    }
    [[nodiscard]] auto IsActive() const noexcept -> bool { return active_; }

    [[nodiscard]] auto ActiveDguiFrame() -> Result<std::reference_wrapper<dgui::Frame>>;

  private:
    [[nodiscard]] static auto Begin(ProductUiHost& owner, imgui_backend::ImGuiBackend& backend,
                                    platform::Window& window, dgui::Runtime& dguiRuntime,
                                    ui_runtime::Runtime& uiRuntime, float deltaSeconds,
                                    const imgui_backend::InputEventHandler& inputHandler)
        -> Result<UiFrameSession>;
    [[nodiscard]] auto End(bool suppressNativeTextInput)
        -> Result<imgui_backend::FinalizedFrameToken>;
    [[nodiscard]] auto Abort() -> Result<void>;
    [[nodiscard]] auto BelongsTo(const ProductUiHost& owner) const noexcept -> bool;
    void ClearActiveRegistration() noexcept;

    ProductUiHost* owner_ = nullptr;
    imgui_backend::ImGuiBackend* backend_ = nullptr;
    platform::Window* window_ = nullptr;
    dgui::Runtime* dguiRuntime_ = nullptr;
    ui_runtime::HostFrameToken hostToken_{};
    std::optional<dgui::Frame> dguiFrame_;
    bool active_ = false;

    friend class ProductUiHost;
};

} // namespace duct::editor
