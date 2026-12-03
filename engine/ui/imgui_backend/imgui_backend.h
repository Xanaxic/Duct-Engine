#pragma once

// Public backend facade.  Native context, font, texture and draw-data types
// stay in the backend implementation; consumers exchange only Duct-owned
// descriptors, handles and lifecycle tokens.

#include "engine/core/error/result.h"
#include "engine/platform/window_chrome.h"
#include "engine/platform/window_types.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_presentation.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/ui/imgui_backend/imgui_font_assets.h"
#include "engine/ui/imgui_backend/imgui_input_event.h"
#include "engine/ui/ui_runtime/ui_frame_contract.h"
#include "engine/ui/ui_runtime/ui_resource_handles.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace duct::rhi {
class Device;
class CommandList;
} // namespace duct::rhi

namespace duct::frame_graph {
class Graph;
} // namespace duct::frame_graph

namespace duct::platform {
class Platform;
class Window;
struct Event;
} // namespace duct::platform

namespace duct::imgui_backend {

namespace detail {
struct ImGuiBackendFaultInjectionAccess;
struct ImGuiViewportPointerStateAccess;
} // namespace detail

enum class MultiViewportPolicy : std::uint8_t {
    Disabled = 0,
    Required,
};

// Opaque backend viewport identity. Consumers never receive ImGuiID or native platform handles;
// the payload may only be used for process-local backend queries.
struct ImGuiPlatformViewportId {
    constexpr ImGuiPlatformViewportId() noexcept = default;
    explicit constexpr ImGuiPlatformViewportId(std::uint64_t value) noexcept : value_(value) {}

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return value_ != 0; }
    [[nodiscard]] constexpr auto Value() const noexcept -> std::uint64_t { return value_; }
    friend constexpr auto operator<=>(ImGuiPlatformViewportId,
                                      ImGuiPlatformViewportId) noexcept = default;

  private:
    std::uint64_t value_ = 0;
};

enum class ImGuiPlatformViewportKind : std::uint8_t {
    Primary,
    Auxiliary,
};

struct ImGuiPlatformViewportInfo {
    ImGuiPlatformViewportId id;
    platform::WindowId windowId;
    ImGuiPlatformViewportKind kind = ImGuiPlatformViewportKind::Primary;
    std::uint32_t logicalWidth = 0;
    std::uint32_t logicalHeight = 0;
    float dpiScale = 0.0F;
    bool active = false;
    bool focused = false;
    bool maximized = false;
};

[[nodiscard]] auto ResolveRequiredMultiViewportSurfaceIntent(rhi::Backend backend)
    -> Result<platform::WindowSurfaceIntent>;

struct TextureBudgetDesc {
    static constexpr std::uint32_t kDefaultMaxTextures = 3;
    std::uint32_t maxTextures = kDefaultMaxTextures;
};

struct MultiViewportBudgetDesc {
    static constexpr std::uint32_t kDefaultMaxManagedAuxiliaryWindows = 32;
    static constexpr std::uint32_t kDefaultMaxQueuedFaults = 32;

    // Counts live and retiring auxiliary Window leases together so a close storm cannot overflow
    // the retirement queue after creation has already succeeded.
    std::uint32_t maxManagedAuxiliaryWindows = kDefaultMaxManagedAuxiliaryWindows;
    std::uint32_t maxQueuedFaults = kDefaultMaxQueuedFaults;
};

struct ImGuiBackendDesc {
    rhi::Device* device = nullptr;
    std::string shaderDir;
    std::vector<std::string> iconAtlasPaths{};
    std::vector<FontAssetDesc> fontAssets{};
    rhi::Format colorFormat = rhi::Format::Undefined;
    std::uint32_t framesInFlight = 0;
    TextureBudgetDesc textureBudget{};

    // Disabled leaves supplemental-window management off; the Editor product
    // render path uses Required, which enables it and fails initialization
    // unless the complete Platform/RHI contract is present.
    MultiViewportPolicy multiViewportPolicy = MultiViewportPolicy::Disabled;
    platform::Platform* platform = nullptr;
    platform::Window* primaryWindow = nullptr;
    rhi::PresentationTargetHandle primaryPresentationTarget{};
    platform::WindowSurfaceIntent supplementalWindowSurfaceIntent =
        platform::WindowSurfaceIntent::NativeHandleOnly;
    rhi::PresentMode supplementalPresentMode = rhi::PresentMode::Fifo;
    MultiViewportBudgetDesc multiViewportBudget{};
};

enum class SupplementalFaultStage : std::uint8_t {
    PlatformWindowCreate,
    PlatformWindowOperation,
    PresentationTargetCreate,
    Resize,
    Acquire,
    Present,
    Retirement,
};

struct SupplementalFault {
    SupplementalFaultStage stage = SupplementalFaultStage::PlatformWindowCreate;
    std::optional<platform::WindowId> windowId;
    std::optional<rhi::PresentationTargetHandle> presentationTarget;
    Error failure;
};

struct SupplementalFrameReportView {
    rhi::GpuProgressValue progress{};
    std::span<const rhi::UnavailablePresentationTarget> unavailable{};
    std::span<const rhi::FailedPresentationTargetAcquire> failedAcquires{};
    std::span<const rhi::PresentationTargetSubmitOutcome> outcomes{};
    bool submitted = false;
};

struct SupplementalDiagnostics {
    std::size_t liveAuxiliaryWindows = 0;
    std::size_t liveAuxiliaryPresentationTargets = 0;
    std::size_t retiringWindowLeases = 0;
    std::size_t pendingRetirementTickets = 0;
    std::size_t unreleasedRetiringTargets = 0;
    std::size_t queuedFaults = 0;
    std::uint32_t managedAuxiliaryWindowBudget = 0;
    std::uint32_t faultQueueBudget = 0;
    bool stickyFatalError = false;
};

struct IconAtlasInfo {
    ui_runtime::UiTextureHandle texture{};
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

struct FinalizedFrameToken {
    std::uint64_t serial = 0;

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return serial != 0; }
    friend constexpr auto operator==(FinalizedFrameToken, FinalizedFrameToken) noexcept
        -> bool = default;
};

struct InputCaptureState {
    bool wantCaptureMouse = false;
    bool wantCaptureKeyboard = false;
    bool wantTextInput = false;
};

class ImGuiBackend {
  public:
    ImGuiBackend() noexcept;
    ~ImGuiBackend();

    ImGuiBackend(const ImGuiBackend&) = delete;
    auto operator=(const ImGuiBackend&) -> ImGuiBackend& = delete;
    ImGuiBackend(ImGuiBackend&&) = delete;
    auto operator=(ImGuiBackend&&) -> ImGuiBackend& = delete;

    [[nodiscard]] auto Initialize(const ImGuiBackendDesc& desc) -> Result<void>;
    void Shutdown() noexcept;

    [[nodiscard]] auto ProcessEvent(const platform::Event& event) -> Result<void>;
    // End queued, native and captured input together. A window limits cancellation to its sources.
    [[nodiscard]] auto CancelInput(std::optional<platform::WindowId> window = std::nullopt)
        -> Result<void>;
    [[nodiscard]] auto ProcessedInputEvents() const noexcept -> std::span<const InputEvent>;

    [[nodiscard]] auto BeginFrame(platform::Window& window, float deltaSeconds,
                                  const InputEventHandler& inputHandler = {})
        -> Result<ui_runtime::HostFrameToken>;
    [[nodiscard]] auto EndFrame(platform::Window& window, ui_runtime::HostFrameToken token,
                                bool suppressNativeTextInput = false)
        -> Result<FinalizedFrameToken>;
    [[nodiscard]] auto AbortFrame(ui_runtime::HostFrameToken token) -> Result<void>;
    [[nodiscard]] auto DiscardFinalizedFrame(FinalizedFrameToken token) -> Result<void>;
    [[nodiscard]] auto Render(rhi::CommandList& commandList, std::uint32_t frameSlot,
                              FinalizedFrameToken token, std::uint64_t renderFrameSerial)
        -> Result<void>;

    [[nodiscard]] bool IsMultiViewportRequired() const noexcept;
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
    [[nodiscard]] bool OwnsSupplementalWindow(platform::WindowId window) const noexcept;
    [[nodiscard]] auto CollectSupplementalTargets() const
        -> Result<std::vector<rhi::PresentationTargetHandle>>;
    [[nodiscard]] auto ProcessSupplementalFrameReport(const SupplementalFrameReportView& report)
        -> Result<void>;
    [[nodiscard]] auto TakeSupplementalFaults() -> Result<std::vector<SupplementalFault>>;
    [[nodiscard]] auto GetSupplementalDiagnostics() const -> Result<SupplementalDiagnostics>;
    [[nodiscard]] auto ServiceSupplementalRetirements(rhi::PresentationRetirementServiceMode mode)
        -> Result<void>;
    [[nodiscard]] auto BuildMultiViewportFrameGraph(
        frame_graph::Graph& frameGraph,
        std::span<const rhi::AcquiredPresentationTarget> acquiredTargets,
        rhi::FrameResourceContext frameResource, std::uint64_t renderFrameSerial,
        FinalizedFrameToken token, rhi::ClearColor clearColor,
        std::span<const frame_graph::ResourceHandle> sampledResources = {}) -> Result<void>;

    [[nodiscard]] auto RegisterTexture(rhi::TextureHandle texture, rhi::SamplerHandle sampler)
        -> Result<ui_runtime::UiTextureHandle>;
    [[nodiscard]] auto UpdateTexture(ui_runtime::UiTextureHandle id, rhi::TextureHandle texture,
                                     rhi::SamplerHandle sampler, std::uint32_t currentFrameSlot)
        -> Result<void>;
    [[nodiscard]] auto ReplaceTextureAfterDrain(ui_runtime::UiTextureHandle id,
                                                rhi::TextureHandle texture,
                                                rhi::SamplerHandle sampler) -> Result<void>;
    [[nodiscard]] auto RequestUnregisterTexture(ui_runtime::UiTextureHandle id) -> Result<void>;
    void NotifyRenderFrameRetired(std::uint64_t renderFrameSerial) noexcept;
    void NotifyRenderFrameCanceled(std::uint64_t renderFrameSerial) noexcept;

    [[nodiscard]] auto InputCaptureState() const -> Result<imgui_backend::InputCaptureState>;

    [[nodiscard]] auto GetFontResolver() noexcept -> ui_theme::IFontResolver&;
    [[nodiscard]] auto GetIconAtlasInfos() const -> Result<std::vector<IconAtlasInfo>>;

  private:
    friend struct detail::ImGuiBackendFaultInjectionAccess;
    friend struct detail::ImGuiViewportPointerStateAccess;

    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::imgui_backend
