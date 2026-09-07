#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/window_id.h"
#include "engine/rendering/rhi/rhi_presentation.h"
#include "engine/ui/imgui_backend/imgui_backend.h"
#include "engine/ui/imgui_backend/imgui_platform_backend_state.h"

#include <memory>
#include <span>
#include <vector>

struct ImGuiContext;
struct ImDrawData;

namespace duct::platform {
class Window;
struct Event;
} // namespace duct::platform

namespace duct::imgui_backend {

class ImGuiPlatformInput;
class ImGuiViewportOwner;
namespace detail {
struct ImGuiViewportPointerStateAccess;
} // namespace detail

// Owns the Dear ImGui PlatformIO/RendererIO multi-viewport adapter. Native
// windows and presentation targets remain Duct-owned; no SDL/API-private type
// crosses this boundary.
class ImGuiViewportBackend {
  public:
    ImGuiViewportBackend() noexcept;
    ~ImGuiViewportBackend();

    ImGuiViewportBackend(const ImGuiViewportBackend&) = delete;
    auto operator=(const ImGuiViewportBackend&) -> ImGuiViewportBackend& = delete;
    ImGuiViewportBackend(ImGuiViewportBackend&&) = delete;
    auto operator=(ImGuiViewportBackend&&) -> ImGuiViewportBackend& = delete;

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
    [[nodiscard]] auto SubmitPlatformViewportHitTest(ImGuiPlatformViewportId viewport,
                                                     platform::WindowHitTestProvider provider)
        -> Result<void>;
    [[nodiscard]] auto MinimizePlatformViewport(ImGuiPlatformViewportId viewport) -> Result<void>;
    [[nodiscard]] auto MaximizeOrRestorePlatformViewport(ImGuiPlatformViewportId viewport)
        -> Result<void>;
    [[nodiscard]] auto ProcessEvent(const platform::Event& event) -> Result<void>;
    // Refreshes physical desktop position/hover after queued events, then applies the cursor to the
    // actual hovered Duct viewport. Required mode must call this immediately before
    // ImGui::NewFrame.
    [[nodiscard]] auto UpdatePointerState(ImGuiPlatformInput& input,
                                          platform::Window& primaryWindow) -> Result<void>;
    [[nodiscard]] auto UpdateImeState(platform::Window& primaryWindow) -> Result<void>;
    [[nodiscard]] auto UpdateAfterRender() -> Result<void>;

    struct ViewportRenderData {
        rhi::PresentationTargetHandle target{};
        const ImDrawData* drawData = nullptr;
        rhi::PresentationTargetInfo acquiredInfo{};
        bool transparentFramebuffer = false;
    };
    [[nodiscard]] auto
    CollectRenderData(std::span<const rhi::AcquiredPresentationTarget> acquired) const
        -> Result<std::vector<ViewportRenderData>>;

    [[nodiscard]] bool OwnsSupplementalWindow(platform::WindowId window) const noexcept;
    [[nodiscard]] auto CollectPresentationTargets() const
        -> Result<std::vector<rhi::PresentationTargetHandle>>;
    [[nodiscard]] auto ProcessFrameReport(const SupplementalPresentationFrameReportView& report)
        -> Result<void>;
    [[nodiscard]] auto TakeFaults() -> Result<std::vector<SupplementalPresentationFault>>;
    [[nodiscard]] auto GetDiagnostics() const -> Result<SupplementalPresentationDiagnostics>;
    [[nodiscard]] auto ServiceRetirements(rhi::PresentationRetirementServiceMode mode)
        -> Result<void>;

  private:
    friend struct detail::ImGuiBackendFaultInjectionAccess;
    friend struct detail::ImGuiViewportPointerStateAccess;

    [[nodiscard]] auto ArmFailureInjection(SupplementalPresentationFaultStage stage)
        -> Result<void>;
    [[nodiscard]] auto PendingFailureInjection() const
        -> Result<std::optional<SupplementalPresentationFaultStage>>;

    std::unique_ptr<ImGuiViewportOwner> owner_;
};

} // namespace duct::imgui_backend
