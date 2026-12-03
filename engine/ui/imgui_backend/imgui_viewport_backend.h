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
    [[nodiscard]] auto SubmitHitTestProvider(ImGuiPlatformViewportId viewport,
                                             platform::WindowHitTestProvider provider)
        -> Result<void>;
    [[nodiscard]] auto Minimize(ImGuiPlatformViewportId viewport) -> Result<void>;
    [[nodiscard]] auto ToggleMaximize(ImGuiPlatformViewportId viewport) -> Result<void>;
    [[nodiscard]] auto SetRelativePointerMode(platform::WindowId window,
                                              platform::WindowRelativePointerMode mode)
        -> Result<void>;
    [[nodiscard]] auto ProcessEvent(const platform::Event& event) -> Result<void>;
    [[nodiscard]] auto HasFocusedWindow() const -> Result<bool>;
    // Capture follows raw arrival and release, independent of ordered UI delivery.
    [[nodiscard]] auto ProcessPointerEvent(const platform::Event& event) -> Result<void>;
    [[nodiscard]] auto CancelPointerInput(std::optional<platform::WindowId> window = std::nullopt)
        -> Result<void>;
    // Maintain the cursor and physical hover every frame before ImGui::NewFrame. Only live
    // position sampling waits for queued coordinates so later motion cannot overtake them.
    // Returns whether the physical pointer admits hover, independently of retained coordinates.
    [[nodiscard]] auto UpdatePointerState(ImGuiPlatformInput& input,
                                          platform::Window& primaryWindow,
                                          bool samplePosition = true) -> Result<bool>;
    [[nodiscard]] auto UpdateImeState(platform::Window& primaryWindow, bool suppressNativeTextInput)
        -> Result<void>;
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
    [[nodiscard]] auto ProcessFrameReport(const SupplementalFrameReportView& report)
        -> Result<void>;
    [[nodiscard]] auto TakeFaults() -> Result<std::vector<SupplementalFault>>;
    [[nodiscard]] auto GetDiagnostics() const -> Result<SupplementalDiagnostics>;
    [[nodiscard]] auto ServiceRetirements(rhi::PresentationRetirementServiceMode mode)
        -> Result<void>;

  private:
    friend struct detail::ImGuiBackendFaultInjectionAccess;
    friend struct detail::ImGuiViewportPointerStateAccess;

    [[nodiscard]] auto ArmFailureInjection(SupplementalFaultStage stage) -> Result<void>;
    [[nodiscard]] auto PendingFailureInjection() const
        -> Result<std::optional<SupplementalFaultStage>>;

    std::unique_ptr<ImGuiViewportOwner> owner_;
};

} // namespace duct::imgui_backend
