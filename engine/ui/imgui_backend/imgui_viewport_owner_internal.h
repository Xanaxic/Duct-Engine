#pragma once

#include "engine/platform/display.h"
#include "imgui_viewport_backend.h"
#include "imgui_viewport_callbacks_internal.h"

#include <memory>
#include <optional>

namespace duct::imgui_backend {

// Backend-private owner for Dear ImGui viewport state, native Window/presentation-target lifetime,
// target-local fault policy, and retirement. ImGuiViewportBackend remains the public lifecycle
// facade; native callback adapters resolve this owner and forward exactly once.
class ImGuiViewportOwner final : public detail::ImGuiViewportCallbackOwner {
  public:
    using ViewportRenderData = ImGuiViewportBackend::ViewportRenderData;

    ImGuiViewportOwner() noexcept;
    ~ImGuiViewportOwner();

    ImGuiViewportOwner(const ImGuiViewportOwner&) = delete;
    auto operator=(const ImGuiViewportOwner&) -> ImGuiViewportOwner& = delete;
    ImGuiViewportOwner(ImGuiViewportOwner&&) = delete;
    auto operator=(ImGuiViewportOwner&&) -> ImGuiViewportOwner& = delete;

    [[nodiscard]] auto SharedPlatformState() noexcept -> detail::ImGuiPlatformBackendUserData*;

    [[nodiscard]] auto Initialize(ImGuiContext* context, const ImGuiBackendDesc& desc)
        -> Result<void>;
    void Shutdown() noexcept;

    [[nodiscard]] bool IsRequired() const noexcept;
    [[nodiscard]] auto QueryPlatformViewport(ImGuiPlatformViewportId viewport) const
        -> Result<ImGuiPlatformViewportInfo>;
    [[nodiscard]] auto ConfigureToolWindow(ImGuiPlatformViewportId viewport,
                                           const platform::WindowSizeConstraints& sizeConstraints)
        -> Result<platform::WindowChromeCapabilities>;
    [[nodiscard]] auto SubmitHitTestProvider(ImGuiPlatformViewportId viewport,
                                             platform::WindowHitTestProvider provider)
        -> Result<void>;
    [[nodiscard]] auto Minimize(ImGuiPlatformViewportId viewport) -> Result<void>;
    [[nodiscard]] auto ToggleMaximize(ImGuiPlatformViewportId viewport) -> Result<void>;
    [[nodiscard]] auto SetRelativePointerMode(platform::WindowId window,
                                              platform::WindowRelativePointerMode mode)
        -> Result<void>;
    [[nodiscard]] auto ProcessEvent(const platform::Event& event) -> Result<void>;
    [[nodiscard]] auto HasPointerInput() const noexcept -> bool;
    [[nodiscard]] auto HasFocusedWindow() const -> Result<bool>;
    [[nodiscard]] auto ProcessPointerEvent(const platform::Event& event) -> Result<void>;
    [[nodiscard]] auto CancelPointerInput(std::optional<platform::WindowId> window = std::nullopt)
        -> Result<void>;
    [[nodiscard]] auto UpdatePointerState(ImGuiPlatformInput& input,
                                          platform::Window& primaryWindow,
                                          bool samplePosition = true) -> Result<bool>;
    [[nodiscard]] auto
    ApplySampledPointerState(ImGuiPlatformInput& input, platform::Window& primaryWindow,
                             std::optional<platform::DesktopLogicalPosition> position,
                             std::optional<platform::WindowId> hoveredWindow) -> Result<bool>;
    [[nodiscard]] auto UpdateImeState(platform::Window& primaryWindow, bool suppressNativeTextInput)
        -> Result<void>;
    [[nodiscard]] auto UpdateAfterRender() -> Result<void>;

    [[nodiscard]] auto
    CollectRenderData(std::span<const rhi::AcquiredPresentationTarget> acquired) const
        -> Result<std::vector<ViewportRenderData>>;

    [[nodiscard]] bool OwnsSupplementalWindow(platform::WindowId window) const noexcept;
    [[nodiscard]] auto CollectPresentationTargets() const
        -> Result<std::vector<rhi::PresentationTargetHandle>>;
    [[nodiscard]] auto ProcessFrameReport(const SupplementalFrameReportView& report)
        -> Result<void>;
    [[nodiscard]] auto TakeFaults() -> Result<std::vector<SupplementalFault>>;
    [[nodiscard]] auto GetDiagnostics() const -> Result<SupplementalDiagnostics>;
    [[nodiscard]] auto ServiceRetirements(rhi::PresentationRetirementServiceMode mode)
        -> Result<void>;

    [[nodiscard]] auto ArmFailureInjection(SupplementalFaultStage stage) -> Result<void>;
    [[nodiscard]] auto PendingFailureInjection() const
        -> Result<std::optional<SupplementalFaultStage>>;

    void OnPlatformCreateWindow(ImGuiViewport* viewport) override;
    void OnPlatformDestroyWindow(ImGuiViewport* viewport) override;
    void OnPlatformShowWindow(ImGuiViewport* viewport) override;
    void OnPlatformSetWindowPosition(ImGuiViewport* viewport, ImVec2 position) override;
    [[nodiscard]] auto OnPlatformGetWindowPosition(ImGuiViewport* viewport) -> ImVec2 override;
    void OnPlatformSetWindowSize(ImGuiViewport* viewport, ImVec2 size) override;
    [[nodiscard]] auto OnPlatformGetWindowSize(ImGuiViewport* viewport) -> ImVec2 override;
    [[nodiscard]] auto OnPlatformGetFramebufferScale(ImGuiViewport* viewport) -> ImVec2 override;
    void OnPlatformSetWindowFocus(ImGuiViewport* viewport) override;
    [[nodiscard]] bool OnPlatformGetWindowFocus(ImGuiViewport* viewport) override;
    [[nodiscard]] bool OnPlatformGetWindowMinimized(ImGuiViewport* viewport) override;
    void OnPlatformSetWindowTitle(ImGuiViewport* viewport, const char* title) override;
    void OnPlatformSetWindowAlpha(ImGuiViewport* viewport, float alpha) override;
    void OnPlatformUpdateWindow(ImGuiViewport* viewport) override;
    [[nodiscard]] float OnPlatformGetWindowDpiScale(ImGuiViewport* viewport) override;
    void OnRendererCreateWindow(ImGuiViewport* viewport) override;
    void OnRendererDestroyWindow(ImGuiViewport* viewport) override;
    void OnRendererSetWindowSize(ImGuiViewport* viewport, ImVec2 size) override;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    detail::ImGuiPlatformBackendUserData platformUserData_{};
};

} // namespace duct::imgui_backend
