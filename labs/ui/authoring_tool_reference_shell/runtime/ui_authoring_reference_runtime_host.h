#pragma once

#include "engine/application/engine_context.h"
#include "engine/core/error/result.h"
#include "engine/platform/event.h"
#include "engine/ui/imgui_backend/imgui_backend.h"
#include "engine/ui/ui_runtime/ui_runtime.h"

#include <chrono>
#include <cstdint>
#include <string>

namespace duct::rhi {
class RHICommandList;
} // namespace duct::rhi

namespace duct::ui_authoring_reference_shell {

class UiAuthoringReferenceRuntimeHost {
  public:
    static constexpr std::uint32_t kFramesInFlight = 2;

    UiAuthoringReferenceRuntimeHost() = default;
    ~UiAuthoringReferenceRuntimeHost();

    UiAuthoringReferenceRuntimeHost(const UiAuthoringReferenceRuntimeHost&) = delete;
    auto operator=(const UiAuthoringReferenceRuntimeHost&)
        -> UiAuthoringReferenceRuntimeHost& = delete;

    void SetShaderDir(std::string shaderDir);
    [[nodiscard]] auto EnsureInitialized(app::EngineContext& engine, std::string& diagnostics)
        -> Result<void>;
    [[nodiscard]] bool IsInitialized() const noexcept;
    [[nodiscard]] auto BeginFrame(app::EngineContext& engine) -> Result<void>;
    [[nodiscard]] auto EndFrame(app::EngineContext& engine) -> Result<void>;
    [[nodiscard]] auto CreateDrawContext() const -> Result<ui_runtime::UiDrawContext>;
    [[nodiscard]] auto Render(rhi::RHICommandList& commandList, std::uint32_t frameSlot)
        -> Result<void>;
    [[nodiscard]] auto ProcessEvent(const platform::Event& event) -> Result<void>;
    [[nodiscard]] bool WantCaptureMouse() const noexcept;
    [[nodiscard]] bool WantCaptureKeyboard() const noexcept;
    void Shutdown() noexcept;

  private:
    std::string shaderDir_;
    imgui_backend::ImGuiBackend imgui_;
    ui_runtime::EditorUiRuntime uiRuntime_;
    std::chrono::steady_clock::time_point lastTime_{};
    bool imguiInitialized_ = false;
    bool haveLastTime_ = false;
};

} // namespace duct::ui_authoring_reference_shell
