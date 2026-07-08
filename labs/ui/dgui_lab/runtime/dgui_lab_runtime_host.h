#pragma once

#include "engine/application/engine_context.h"
#include "engine/core/error/result.h"
#include "engine/platform/event.h"
#include "engine/ui/imgui_backend/imgui_backend.h"
#include "engine/ui/imgui_theme/imgui_theme.h"
#include "engine/ui/ui_runtime/ui_runtime.h"
#include "labs/ui/dgui_lab/dgui_lab_app_state.h"

#include <chrono>
#include <cstdint>
#include <string>

namespace duct::rhi {
class RHICommandList;
} // namespace duct::rhi

namespace duct::dgui_lab {

class DguiLabRuntimeHost {
  public:
    static constexpr std::uint32_t kFramesInFlight = 2;

    DguiLabRuntimeHost() = default;
    ~DguiLabRuntimeHost();

    DguiLabRuntimeHost(const DguiLabRuntimeHost&) = delete;
    auto operator=(const DguiLabRuntimeHost&) -> DguiLabRuntimeHost& = delete;

    void SetShaderDir(std::string shaderDir);
    [[nodiscard]] auto EnsureInitialized(app::EngineContext& engine,
                                         DguiLabDiagnostics& diagnostics) -> Result<void>;
    [[nodiscard]] bool IsInitialized() const noexcept;
    [[nodiscard]] auto BeginFrame(app::EngineContext& engine) -> Result<void>;
    [[nodiscard]] auto EndFrame(app::EngineContext& engine) -> Result<void>;
    [[nodiscard]] auto CreateDrawContext() const -> Result<ui_runtime::UiDrawContext>;
    [[nodiscard]] auto Render(rhi::RHICommandList& commandList, std::uint32_t frameSlot)
        -> Result<void>;
    [[nodiscard]] auto ProcessEvent(const platform::Event& event) -> Result<void>;
    [[nodiscard]] bool WantCaptureMouse() const noexcept;
    [[nodiscard]] bool WantCaptureKeyboard() const noexcept;
    [[nodiscard]] auto ThemeStore() noexcept -> imgui_theme::EditorThemeRuntimeStore&;
    [[nodiscard]] auto ReapplyTheme(const imgui_theme::EditorThemeSourceTokens& src)
        -> Result<void>;
    void Shutdown() noexcept;

  private:
    std::string shaderDir_;
    imgui_backend::ImGuiBackend imgui_;
    bool imguiInitialized_ = false;
    ui_runtime::EditorUiRuntime uiRuntime_;
    std::chrono::steady_clock::time_point lastTime_{};
    bool haveLastTime_ = false;
};

} // namespace duct::dgui_lab
