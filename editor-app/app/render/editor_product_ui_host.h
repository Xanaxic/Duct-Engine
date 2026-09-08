#pragma once

#include "editor_interactive_resize_controller.h"
#include "editor_product_ui_backend.h"
#include "editor_ui_frame_session.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/result.h"
#include "engine/platform/event.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/dgui/dgui_platform_viewport.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"
#include "engine/ui/imgui_backend/imgui_backend.h"
#include "engine/ui/ui_runtime/ui_runtime.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace duct::frame_graph {
class FrameGraph;
}

namespace duct::platform {
class Window;
}

namespace duct::rhi {
class RHICommandList;
class RHIDevice;
} // namespace duct::rhi

namespace duct::editor {

enum class UiHostState : std::uint8_t {
    Cold,
    Ready,
    FrameActive,
    RebuildPending,
    Failed,
    Destroyed,
};

struct ProductUiHostDesc {
    std::string shaderDir;
    std::uint32_t framesInFlight = 0;
    ui_theme::UiThemeId themeId = ui_theme::UiThemeId::EditorGraphite;
    std::string ownerName;
    ProductUiBackendOptions backendOptions{};
    // Product/accessibility multiplier only. Platform framebuffer scale is
    // resolved and owned by ProductUiHost.
    float initialUserScale = 1.0F;
};

[[nodiscard]] auto BuildProductUiHostDesc(std::string shaderDir,
                                                      std::uint32_t framesInFlight)
    -> ProductUiHostDesc;

struct ProductUiEventResult {
    bool initialized = false;
    bool interactionFrozen = false;
    imgui_backend::UiInputCaptureState capture{};
};

namespace detail {
[[nodiscard]] auto ShouldRequestUiScaleRebuild(float currentDisplayScale,
                                                     float currentUserScale,
                                                     float requestedUserScale,
                                                     std::optional<float> notifiedDisplayScale)
    -> Result<bool>;
}

class ProductUiHost final : public render::IFrameRetirementSubscriber,
                                  public IManagedWindowPlatform {
  public:
    ProductUiHost() = default;
    ~ProductUiHost();

    ProductUiHost(const ProductUiHost&) = delete;
    auto operator=(const ProductUiHost&) -> ProductUiHost& = delete;
    ProductUiHost(ProductUiHost&&) = delete;
    auto operator=(ProductUiHost&&) -> ProductUiHost& = delete;

    [[nodiscard]] auto Initialize(app::EngineContext& engine, const ProductUiHostDesc& desc)
        -> Result<void>;

    [[nodiscard]] auto ProcessEvent(const platform::Event& event)
        -> Result<ProductUiEventResult>;

    [[nodiscard]] auto BeginFrame(platform::Window& window, float deltaSeconds)
        -> Result<UiFrameSession>;
    [[nodiscard]] auto FinalizeFrame(UiFrameSession&& session) -> Result<void>;
    [[nodiscard]] auto AbortFrame(UiFrameSession&& session) -> Result<void>;

    [[nodiscard]] auto HasFinalizedFrame() const noexcept -> bool;
    [[nodiscard]] auto DiscardFinalizedFrame() -> Result<void>;

    [[nodiscard]] auto RenderFinalizedFrame(rhi::RHICommandList& commandList,
                                            std::uint32_t frameSlot,
                                            render::RenderFrameSerial renderSerial) -> Result<void>;
    [[nodiscard]] auto
    BuildMultiViewportFrameGraph(frame_graph::FrameGraph& frameGraph,
                                 std::span<const rhi::AcquiredPresentationTarget> acquiredTargets,
                                 rhi::FrameResourceContext frameResource,
                                 render::RenderFrameSerial renderSerial, rhi::ClearColor clearColor,
                                 std::span<const frame_graph::ResourceHandle> sampledResources = {})
        -> Result<void>;

    [[nodiscard]] auto IsMultiViewportRequired() const noexcept -> bool;
    [[nodiscard]] auto OwnsSupplementalWindow(platform::WindowId window) const noexcept -> bool;
    [[nodiscard]] auto CollectSupplementalPresentationTargets() const
        -> Result<std::vector<rhi::PresentationTargetHandle>>;
    [[nodiscard]] auto ProcessSupplementalPresentationFrameReport(
        const imgui_backend::SupplementalPresentationFrameReportView& report) -> Result<void>;
    [[nodiscard]] auto TakeSupplementalPresentationFaults()
        -> Result<std::vector<imgui_backend::SupplementalPresentationFault>>;
    [[nodiscard]] auto GetSupplementalPresentationDiagnostics() const
        -> Result<imgui_backend::SupplementalPresentationDiagnostics>;
    [[nodiscard]] auto
    ServiceSupplementalPresentationRetirements(rhi::PresentationRetirementServiceMode mode)
        -> Result<void>;
    [[nodiscard]] auto QueryPlatformViewport(dgui::PlatformViewportId viewport) const
        -> Result<dgui::PlatformViewportInfo> override;
    [[nodiscard]] auto ConfigureToolWindow(dgui::PlatformViewportId viewport,
                                           const platform::WindowSizeConstraints& sizeConstraints)
        -> Result<platform::WindowChromeCapabilities> override;
    [[nodiscard]] auto SubmitHitTestProvider(dgui::PlatformViewportId viewport,
                                             platform::WindowHitTestProvider provider)
        -> Result<void> override;
    [[nodiscard]] auto Minimize(dgui::PlatformViewportId viewport) -> Result<void> override;
    [[nodiscard]] auto MaximizeOrRestore(dgui::PlatformViewportId viewport)
        -> Result<void> override;
    [[nodiscard]] auto HandleFramebufferResized(std::uint32_t width, std::uint32_t height)
        -> Result<void>;
    void NotifyPresentSucceeded(std::uint32_t width, std::uint32_t height) noexcept;

    [[nodiscard]] auto RegisterTexture(rhi::TextureHandle texture, rhi::SamplerHandle sampler)
        -> Result<ui_runtime::UiTextureHandle>;
    [[nodiscard]] auto UpdateTextureForCurrentFrame(ui_runtime::UiTextureHandle handle,
                                                    rhi::TextureHandle texture,
                                                    rhi::SamplerHandle sampler,
                                                    std::uint32_t frameSlot) -> Result<void>;
    [[nodiscard]] auto RequestUnregisterTexture(ui_runtime::UiTextureHandle handle) -> Result<void>;

    [[nodiscard]] auto InputCaptureState() const -> Result<imgui_backend::UiInputCaptureState>;

    [[nodiscard]] auto WouldScaleChange(float userScale,
                                        std::optional<float> notifiedDisplayScale) const
        -> Result<bool>;
    [[nodiscard]] auto RequestScaleRebuild(platform::Window& window, float userScale,
                                           std::optional<float> notifiedDisplayScale)
        -> Result<void>;
    [[nodiscard]] auto RebuildAfterDrain(app::EngineContext& engine) -> Result<void>;
    [[nodiscard]] auto ShutdownAfterDrain(app::EngineContext& engine) -> Result<void>;

    void OnFrameSlotRetired(render::RenderFrameSlot slot,
                            render::RenderFrameSerial serial) override;
    void OnFrameSlotCanceled(render::RenderFrameSlot slot,
                             render::RenderFrameSerial serial) override;

    [[nodiscard]] auto IsInitialized() const noexcept -> bool;
    [[nodiscard]] auto State() const noexcept -> UiHostState;
    [[nodiscard]] auto ScaleEnvironment() const noexcept -> const ui_runtime::UiScaleEnvironment&;
    [[nodiscard]] auto HasLiveGeneration() const noexcept -> bool;
    [[nodiscard]] auto UiRuntime() noexcept -> ui_runtime::Runtime&;
    [[nodiscard]] auto Runtime() noexcept -> dgui::Runtime&;

  private:
    [[nodiscard]] auto InitializeGeneration(app::EngineContext& engine) -> Result<void>;
    [[nodiscard]] auto ResolveScaleEnvironment(platform::Window& window, float userScale) const
        -> Result<ui_runtime::UiScaleEnvironment>;
    [[nodiscard]] auto DestroyGenerationAfterDrain() -> Result<void>;
    void RollbackPartialGeneration() noexcept;
    [[nodiscard]] auto RequireBackend(std::string_view operation) const
        -> Result<imgui_backend::ImGuiBackend*>;
    void TransitionToFailed() noexcept;

    ProductUiHostDesc desc_{};
    std::unique_ptr<imgui_backend::ImGuiBackend> backend_;
    ui_runtime::Runtime uiRuntime_{};
    dgui::Runtime dguiRuntime_{};
    InteractiveResizeController resizeController_{};
    std::optional<imgui_backend::UiBackendFinalizedFrameToken> finalizedFrame_;
    UiHostState state_ = UiHostState::Cold;
    ui_runtime::UiScaleEnvironment scaleEnvironment_{};
    std::optional<ui_runtime::UiScaleEnvironment> requestedScaleEnvironment_;
    float displayScale_ = 0.0F;
    std::optional<float> requestedDisplayScale_;
    std::optional<platform::WindowId> primaryWindow_;
    bool generationLive_ = false;
};

} // namespace duct::editor
