#include "labs/multi_window_lab/multi_window_lab_render_path.h"

#include "labs/multi_window_lab/scripted_detach_redock.h"

#include "engine/application/engine_context.h"
#include "engine/application/prepared_render_frame_cleanup.h"
#include "engine/application/render_frame_resource_binding.h"
#include "engine/application/rhi_frame_retirement_waiter.h"
#include "engine/core/error/error_code.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/platform/event.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/ui/imgui_backend/imgui_backend.h"
#include "engine/ui/imgui_backend/imgui_backend_fault_injection_internal.h"
#include "engine/ui/imgui_backend/imgui_font_assets.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace duct::multi_window_lab {

namespace {

constexpr log::Category kLogCategory{"MultiWindowLab"};
constexpr std::uint32_t kFramesInFlight = 2;
constexpr render::OwnerThreadToken kRenderOwner{1};
constexpr std::size_t kMaximumDiagnosticFaults = 16;
constexpr std::size_t kFrameTimeSampleCount = 180;
constexpr std::uint32_t kManualBaselineWarmupFrames = 8;
constexpr std::uint32_t kScriptedCleanupStableFrames = 8;
constexpr std::uint32_t kScriptedCleanupTimeoutFrames = 600;
constexpr const char* kInspectorDockLabel = "Synthetic Inspector###Synthetic Inspector";
constexpr const char* kHierarchyDockLabel = "Synthetic Hierarchy";
constexpr const char* kMetricsDockLabel = "Synthetic Metrics";

[[nodiscard]] auto ValidateContext(const app::EngineContext& context) -> Result<void> {
    if (context.platform == nullptr || context.window == nullptr || context.rhiDevice == nullptr ||
        context.vfs == nullptr || !context.primaryWindowId.IsValid() ||
        !context.primaryPresentationTarget.IsValid()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "MultiWindowLab requires Platform, primary Window/identity/target, RHI and VFS",
            ErrorSubsystem::Editor);
    }
    return app::ValidateRenderDeviceContext(context);
}

[[nodiscard]] auto SurfaceIntentForBackend(rhi::Backend backend) -> platform::WindowSurfaceIntent {
    switch (backend) {
    case rhi::Backend::Vulkan:
        return platform::WindowSurfaceIntent::VulkanSurface;
    case rhi::Backend::D3D12:
        return platform::WindowSurfaceIntent::NativeHandleOnly;
    }
    return platform::WindowSurfaceIntent::NativeHandleOnly;
}

[[nodiscard]] auto FormatName(rhi::Format format) noexcept -> const char* {
    switch (format) {
    case rhi::Format::Undefined:
        return "Undefined";
    case rhi::Format::B8G8R8A8_UNorm:
        return "B8G8R8A8_UNorm";
    case rhi::Format::R8G8B8A8_UNorm:
        return "R8G8B8A8_UNorm";
    case rhi::Format::B8G8R8A8_SRGB:
        return "B8G8R8A8_SRGB";
    case rhi::Format::R8G8B8A8_SRGB:
        return "R8G8B8A8_SRGB";
    case rhi::Format::R16G16B16A16_SFloat:
        return "R16G16B16A16_SFloat";
    case rhi::Format::R16G16_SFloat:
        return "R16G16_SFloat";
    case rhi::Format::D32_SFloat:
        return "D32_SFloat";
    case rhi::Format::D16_UNorm:
        return "D16_UNorm";
    }
    return "unknown";
}

[[nodiscard]] auto BuildPrimaryOutputSet(app::EngineContext& engine)
    -> Result<render::RenderOutputSetDesc> {
    auto info = engine.rhiDevice->GetPresentationTargetInfo(engine.primaryPresentationTarget);
    if (info.IsErr()) {
        return duct::PropagateError(std::move(info).TakeError(),
                                    "MultiWindowLab primary target query");
    }
    const auto target = info.Unwrap();
    if (target.windowId != engine.primaryWindowId || target.colorFormat == rhi::Format::Undefined ||
        target.width == 0 || target.height == 0) {
        return Result<render::RenderOutputSetDesc>::Err(
            ErrorCode::InvalidData,
            "MultiWindowLab primary target violates identity/format/extent contract",
            ErrorSubsystem::Editor);
    }

    render::RenderOutputSetDesc outputs;
    outputs.outputs.push_back(render::RenderOutputDesc{
        .outputId = render::RenderOutputId{"multi_window_lab.primary"},
        .surfaceId = render::RenderSurfaceId{"multi_window_lab.primary.window"},
        .kind = render::RenderOutputKind::Swapchain,
        .format = target.colorFormat,
        .extent = render::RenderExtent2D{.width = target.width, .height = target.height},
        .extentPolicy = render::RenderViewportExtentPolicy::SameFrameLayoutResolved,
        .viewArray = {},
    });
    return Result<render::RenderOutputSetDesc>::Ok(std::move(outputs));
}

[[nodiscard]] auto FaultStageName(imgui_backend::SupplementalPresentationFaultStage stage) -> const
    char* {
    using Stage = imgui_backend::SupplementalPresentationFaultStage;
    switch (stage) {
    case Stage::PlatformWindowCreate:
        return "platform-window-create";
    case Stage::PresentationTargetCreate:
        return "presentation-target-create";
    case Stage::Resize:
        return "resize";
    case Stage::Acquire:
        return "acquire";
    case Stage::Present:
        return "present";
    case Stage::Retirement:
        return "retirement";
    }
    return "unknown";
}

[[nodiscard]] auto FaultStageForInjection(MultiWindowLabFailureInjection injection)
    -> Result<imgui_backend::SupplementalPresentationFaultStage> {
    using Stage = imgui_backend::SupplementalPresentationFaultStage;
    switch (injection) {
    case MultiWindowLabFailureInjection::PresentationTargetCreate:
        return Result<Stage>::Ok(Stage::PresentationTargetCreate);
    case MultiWindowLabFailureInjection::Resize:
        return Result<Stage>::Ok(Stage::Resize);
    case MultiWindowLabFailureInjection::Present:
        return Result<Stage>::Ok(Stage::Present);
    case MultiWindowLabFailureInjection::Release:
        return Result<Stage>::Ok(Stage::Retirement);
    case MultiWindowLabFailureInjection::None:
        return Result<Stage>::Err(ErrorCode::InvalidData,
                                  "Failure injection 'none' cannot be armed",
                                  ErrorSubsystem::Editor);
    }
    return Result<Stage>::Err(ErrorCode::InvalidData, "Unknown multi-window failure injection",
                              ErrorSubsystem::Editor);
}

class ImGuiFrameScope final {
  public:
    ImGuiFrameScope(imgui_backend::ImGuiBackend& backend, platform::Window& window,
                    ui_runtime::UiHostFrameToken token) noexcept
        : backend_(backend), window_(window), token_(token) {}

    ImGuiFrameScope(const ImGuiFrameScope&) = delete;
    auto operator=(const ImGuiFrameScope&) -> ImGuiFrameScope& = delete;

    ~ImGuiFrameScope() {
        if (!active_) {
            return;
        }
        auto aborted = backend_.AbortFrame(token_);
        if (aborted.IsErr()) {
            DUCT_LOG_ERROR(kLogCategory, "ImGui frame abort failed: %s",
                           std::string(aborted.GetError().Message()).c_str());
        }
    }

    [[nodiscard]] auto End() -> Result<imgui_backend::UiBackendFinalizedFrameToken> {
        active_ = false;
        return backend_.EndFrame(window_, token_);
    }

  private:
    imgui_backend::ImGuiBackend& backend_;
    platform::Window& window_;
    ui_runtime::UiHostFrameToken token_{};
    bool active_ = true;
};

[[nodiscard]] auto AverageFrameTime(const std::vector<float>& samples) noexcept -> float {
    if (samples.empty()) {
        return 0.0F;
    }
    float sum = 0.0F;
    for (float sample : samples) {
        sum += sample;
    }
    return sum / static_cast<float>(samples.size());
}

[[nodiscard]] auto ResourceCount(const rhi::RhiResourceLeakReport& report) noexcept -> std::size_t {
    return report.committedResources.size() + report.backingResources.size();
}

[[nodiscard]] bool
DescriptorLiveCountsMatch(const rhi::RhiDescriptorHeapDiagnostics& baseline,
                          const rhi::RhiDescriptorHeapDiagnostics& current) noexcept {
    if (baseline.supported != current.supported) {
        return false;
    }
    return !baseline.supported ||
           (baseline.viewDescriptors.liveCount == current.viewDescriptors.liveCount &&
            baseline.samplerDescriptors.liveCount == current.samplerDescriptors.liveCount);
}

} // namespace

struct MultiWindowLabRenderPath::Impl {
    MultiWindowLabOptions options{};
    std::string shaderDir;
    imgui_backend::ImGuiBackend imgui;
    bool imguiInitialized = false;
    app::RhiFrameRetirementWaiter retirementWaiter;
    std::optional<render::RenderFrameLifecycle> lifecycle;
    bool retirementSubscriberRegistered = false;
    std::optional<render::FrameToken> activeToken;
    std::optional<app::RenderFrameResourceContext> activeFrameResource;
    render::RenderFrameSerial activeSerial{};
    std::optional<imgui_backend::UiBackendFinalizedFrameToken> finalizedUiFrame;

    std::chrono::steady_clock::time_point lastTick{};
    bool haveLastTick = false;
    std::uint64_t frameCount = 0;
    std::vector<float> frameTimesMs{};
    bool initialDockLayoutBuilt = false;
    std::array<bool, 3> toolWindowsOpen{true, true, true};
    std::array<char, 256> unicodeInput{};
    std::string inspectorLabel{kInspectorDockLabel};
    ScriptedDetachRedock scriptedScenario{};
    bool scriptedQuitRequested = false;
    bool scriptedPassLogged = false;
    bool scriptedBaselineCaptured = false;
    bool manualBaselineCaptured = false;
    std::uint32_t scriptedCleanupStableFrames = 0;
    std::uint32_t scriptedCleanupWaitFrames = 0;
    std::string scriptedCertificationDiagnostic{"not started"};

    std::vector<rhi::PresentationTargetHandle> lastCollectedTargets{};
    rhi::GpuProgressValue lastSubmittedProgress{};
    std::uint64_t submittedReportCount = 0;
    std::uint64_t inactiveReportCount = 0;
    std::uint64_t lifecycleDrainCount = 0;
    std::uint32_t lastUnavailableCount = 0;
    std::uint32_t lastAcquireFailureCount = 0;
    std::uint32_t lastPresentedCount = 0;
    std::uint32_t lastPresentFailureCount = 0;
    std::deque<std::string> faultDiagnostics{};
    rhi::RhiResourceLeakReport resourceSnapshot{};
    rhi::RhiDescriptorHeapDiagnostics descriptorSnapshot{};
    rhi::RhiDescriptorHeapDiagnostics baselineDescriptorSnapshot{};
    imgui_backend::SupplementalPresentationDiagnostics supplementalDiagnostics{};
    std::uint64_t baselineResourceCount = 0;
    std::string runtimeDiagnostic{};
    std::string injectionDiagnostic{"no one-shot failure is armed"};

    [[nodiscard]] auto ArmFailureInjection(MultiWindowLabFailureInjection injection)
        -> Result<void> {
        auto stage = FaultStageForInjection(injection);
        if (stage.IsErr()) {
            return Result<void>::Err(std::move(stage).TakeError());
        }
        auto armed = imgui_backend::detail::ImGuiBackendFaultInjectionAccess::ArmOneShot(
            imgui, stage.Unwrap());
        if (armed.IsErr()) {
            return duct::PropagateError(std::move(armed).TakeError(),
                                        "Arm multi-window one-shot failure");
        }
        injectionDiagnostic =
            std::string("armed: ") + MultiWindowLabFailureInjectionName(injection);
        return Result<void>::Ok();
    }

    void TryArmFailureInjection(MultiWindowLabFailureInjection injection) {
        auto armed = ArmFailureInjection(injection);
        if (armed.IsErr()) {
            runtimeDiagnostic = std::string(armed.GetError().Message());
        } else {
            runtimeDiagnostic.clear();
        }
    }

    [[nodiscard]] auto EnsureInitialized(app::EngineContext& engine) -> Result<void> {
        if (imguiInitialized) {
            return Result<void>::Ok();
        }
        auto targetInfo =
            engine.rhiDevice->GetPresentationTargetInfo(engine.primaryPresentationTarget);
        if (targetInfo.IsErr()) {
            return duct::PropagateError(std::move(targetInfo).TakeError(),
                                        "MultiWindowLab target query");
        }
        auto dpi = engine.window->GetDisplayScale();
        if (dpi.IsErr()) {
            return duct::PropagateError(std::move(dpi).TakeError(), "MultiWindowLab DPI query");
        }
        auto fonts = imgui_backend::BuildDuctGraphiteFontAssets(*engine.vfs, dpi.Unwrap());
        if (fonts.IsErr()) {
            return Result<void>::Err(std::move(fonts).TakeError());
        }
        auto imeProbeFont = engine.vfs->Resolve("/engine/ui/fonts/DuctImeProbe-Regular.otf");
        if (imeProbeFont.IsErr()) {
            return duct::PropagateError(std::move(imeProbeFont).TakeError(),
                                        "MultiWindowLab IME probe font");
        }
        auto fontAssets = std::move(fonts).Unwrap();
        fontAssets.insert(
            fontAssets.begin(),
            imgui_backend::UiFontAssetDesc{
                .family = "Duct IME Probe",
                .style = "Regular",
                .path = imeProbeFont.Unwrap(),
                .sizePx = 14.0F * dpi.Unwrap(),
                .glyphCoverage = imgui_backend::UiFontGlyphCoverage::SimplifiedChineseCommon,
            });

        imgui_backend::ImGuiBackendDesc desc;
        desc.device = engine.rhiDevice;
        desc.shaderDir = shaderDir;
        desc.fontAssets = std::move(fontAssets);
        desc.colorFormat = targetInfo.Unwrap().colorFormat;
        desc.framesInFlight = kFramesInFlight;
        desc.multiViewportPolicy = imgui_backend::MultiViewportPolicy::Required;
        desc.platform = engine.platform;
        desc.primaryWindow = engine.window;
        desc.primaryPresentationTarget = engine.primaryPresentationTarget;
        desc.supplementalWindowSurfaceIntent =
            SurfaceIntentForBackend(engine.rhiDevice->GetBackend());
        desc.supplementalPresentMode = rhi::PresentMode::Fifo;
        auto initialized = imgui.Initialize(desc);
        if (initialized.IsErr()) {
            return initialized;
        }
        // The certification surface must create a native viewport even when the main window fills
        // the usable monitor area. Product activation policy remains outside this deletable lab.
        ImGui::GetIO().ConfigViewportsNoAutoMerge = true;
        if (options.initialFailureInjection != MultiWindowLabFailureInjection::None) {
            auto armed = ArmFailureInjection(options.initialFailureInjection);
            if (armed.IsErr()) {
                imgui.Shutdown();
                return armed;
            }
        }
        imguiInitialized = true;
        resourceSnapshot = engine.rhiDevice->CaptureResourceLeakReport();
        descriptorSnapshot = engine.rhiDevice->CaptureDescriptorHeapDiagnostics();
        auto supplemental = imgui.GetSupplementalPresentationDiagnostics();
        if (supplemental.IsErr()) {
            imgui.Shutdown();
            imguiInitialized = false;
            return Result<void>::Err(std::move(supplemental).TakeError());
        }
        supplementalDiagnostics = supplemental.Unwrap();
        if (options.mode == MultiWindowLabMode::Scripted) {
            StartScriptedScenario(options.scriptedCycles);
        }
        DUCT_LOG_INFO(kLogCategory, "Required multi-window backend initialized (%s)",
                      rhi::BackendName(engine.rhiDevice->GetBackend()));
        return Result<void>::Ok();
    }

    void BuildInitialDockLayout(ImGuiID dockspaceId, const ImGuiViewport& viewport) {
        if (initialDockLayoutBuilt) {
            return;
        }
        ImGui::DockBuilderRemoveNode(dockspaceId);
        const ImGuiDockNodeFlags rootFlags =
            static_cast<ImGuiDockNodeFlags>(ImGuiDockNodeFlags_DockSpace) |
            static_cast<ImGuiDockNodeFlags>(ImGuiDockNodeFlags_PassthruCentralNode);
        ImGui::DockBuilderAddNode(dockspaceId, rootFlags);
        ImGui::DockBuilderSetNodePos(dockspaceId, viewport.WorkPos);
        ImGui::DockBuilderSetNodeSize(dockspaceId, viewport.WorkSize);

        ImGuiID remaining = dockspaceId;
        const ImGuiID hierarchy =
            ImGui::DockBuilderSplitNode(remaining, ImGuiDir_Left, 0.22F, nullptr, &remaining);
        const ImGuiID inspector =
            ImGui::DockBuilderSplitNode(remaining, ImGuiDir_Right, 0.28F, nullptr, &remaining);
        ImGui::DockBuilderDockWindow(kHierarchyDockLabel, hierarchy);
        ImGui::DockBuilderDockWindow(kInspectorDockLabel, inspector);
        ImGui::DockBuilderDockWindow(kMetricsDockLabel, remaining);
        ImGui::DockBuilderFinish(dockspaceId);
        initialDockLayoutBuilt = true;
    }

    void DrawHierarchy() {
        if (!toolWindowsOpen[0]) {
            return;
        }
        if (ImGui::Begin(kHierarchyDockLabel, &toolWindowsOpen[0])) {
            ImGui::TextUnformatted("Synthetic scene tree (no product semantics)");
            if (ImGui::TreeNode("Root")) {
                ImGui::BulletText("Camera Rig");
                if (ImGui::TreeNode("Assembly")) {
                    ImGui::BulletText("Frame A");
                    ImGui::BulletText("Frame B");
                    ImGui::TreePop();
                }
                ImGui::BulletText("Diagnostic Light");
                ImGui::TreePop();
            }
            ImGui::SeparatorText("Interaction");
            ImGui::TextWrapped(
                "Drag this tab outside the main window to create another native viewport. "
                "Drag it back onto a docking preview to retire that viewport.");
        }
        ImGui::End();
    }

    void DrawInspector() {
        if (!toolWindowsOpen[1]) {
            return;
        }
        if (ImGui::Begin(inspectorLabel.c_str(), &toolWindowsOpen[1])) {
            static float gain = 0.65F;
            static int mode = 1;
            ImGui::TextUnformatted("Synthetic property surface");
            ImGui::SliderFloat("Gain", &gain, 0.0F, 1.0F);
            ImGui::RadioButton("Mode A", &mode, 0);
            ImGui::SameLine();
            ImGui::RadioButton("Mode B", &mode, 1);
            ImGui::SeparatorText("UTF-8 and IME probe");
            ImGui::TextUnformatted("Type exactly: 中文输入测试");
            ImGui::InputText("Input", unicodeInput.data(), unicodeInput.size());
            if (ImGui::Button("Apply input as native title") && unicodeInput[0] != '\0') {
                inspectorLabel = std::string(unicodeInput.data()) + "###Synthetic Inspector";
            }
            ImGui::SameLine();
            if (ImGui::Button("Reset title")) {
                inspectorLabel = kInspectorDockLabel;
            }
            ImGui::TextWrapped(
                "For the IME gate, focus this input in main and detached states and verify the "
                "candidate window follows the active native viewport.");
        }
        ImGui::End();
    }

    void DrawMetrics() {
        if (!toolWindowsOpen[2]) {
            return;
        }
        if (ImGui::Begin(kMetricsDockLabel, &toolWindowsOpen[2])) {
            const float averageMs = AverageFrameTime(frameTimesMs);
            ImGui::Text("frame: %llu", static_cast<unsigned long long>(frameCount));
            ImGui::Text("average CPU frame interval: %.3f ms", averageMs);
            ImGui::Text("sample count: %zu", frameTimesMs.size());
            if (!frameTimesMs.empty()) {
                ImGui::PlotLines("Frame interval (ms)", frameTimesMs.data(),
                                 static_cast<int>(frameTimesMs.size()), 0, nullptr, 0.0F, 40.0F,
                                 ImVec2{0.0F, 100.0F});
            }
            ImGui::SeparatorText("Pacing gate");
            ImGui::TextWrapped(
                "Detach all three synthetic tools for four native windows. Resize them "
                "independently, then minimize the primary while an auxiliary remains visible.");
        }
        ImGui::End();
    }

    [[nodiscard]] auto RefreshDiagnostics(app::EngineContext& engine, bool force = false)
        -> Result<void> {
        if (!force && (frameCount % 30U) != 0U) {
            return Result<void>::Ok();
        }
        resourceSnapshot = engine.rhiDevice->CaptureResourceLeakReport();
        descriptorSnapshot = engine.rhiDevice->CaptureDescriptorHeapDiagnostics();
        auto supplemental = imgui.GetSupplementalPresentationDiagnostics();
        if (supplemental.IsErr()) {
            return Result<void>::Err(std::move(supplemental).TakeError());
        }
        supplementalDiagnostics = supplemental.Unwrap();
        return Result<void>::Ok();
    }

    void CaptureManualBaselineIfReady(app::EngineContext& engine) {
        if (options.mode != MultiWindowLabMode::Manual || manualBaselineCaptured ||
            frameCount < kManualBaselineWarmupFrames ||
            ImGui::GetPlatformIO().Viewports.Size != 1 || !lastCollectedTargets.empty() ||
            supplementalDiagnostics.liveAuxiliaryWindows != 0 ||
            supplementalDiagnostics.retiringWindowLeases != 0 ||
            supplementalDiagnostics.liveAuxiliaryPresentationTargets != 0 ||
            supplementalDiagnostics.unreleasedRetiringTargets != 0 ||
            supplementalDiagnostics.pendingRetirementTickets != 0 ||
            supplementalDiagnostics.queuedFaults != 0 || supplementalDiagnostics.stickyFatalError) {
            return;
        }

        resourceSnapshot = engine.rhiDevice->CaptureResourceLeakReport();
        baselineResourceCount = ResourceCount(resourceSnapshot);
        descriptorSnapshot = engine.rhiDevice->CaptureDescriptorHeapDiagnostics();
        baselineDescriptorSnapshot = descriptorSnapshot;
        manualBaselineCaptured = true;
    }

    [[nodiscard]] auto ServiceLifecycleRetirementSafePoint() -> Result<void> {
        auto diagnostics = imgui.GetSupplementalPresentationDiagnostics();
        if (diagnostics.IsErr()) {
            return Result<void>::Err(std::move(diagnostics).TakeError());
        }
        supplementalDiagnostics = diagnostics.Unwrap();
        if (supplementalDiagnostics.retiringWindowLeases == 0 &&
            supplementalDiagnostics.pendingRetirementTickets == 0 &&
            supplementalDiagnostics.unreleasedRetiringTargets == 0) {
            return Result<void>::Ok();
        }

        // This Tick entry is outside both the ImGui frame and the RHI presentation batch. The lab
        // explicitly authorizes the backend's lifecycle drain here so a backend without pollable
        // WSI completion (currently D3D12/DXGI) cannot leave a Window lease pending forever. Never
        // move this call into an ImGui callback, Window destructor, or ordinary per-frame path.
        auto serviced = imgui.ServiceSupplementalPresentationRetirements(
            rhi::PresentationRetirementServiceMode::AllowPresentQueueDrain);
        if (serviced.IsErr()) {
            return duct::PropagateError(std::move(serviced).TakeError(),
                                        "MultiWindowLab lifecycle retirement safe point");
        }
        ++lifecycleDrainCount;

        diagnostics = imgui.GetSupplementalPresentationDiagnostics();
        if (diagnostics.IsErr()) {
            return Result<void>::Err(std::move(diagnostics).TakeError());
        }
        supplementalDiagnostics = diagnostics.Unwrap();
        return Result<void>::Ok();
    }

    void StartScriptedScenario(std::uint32_t cycles) {
        toolWindowsOpen[1] = true;
        scriptedBaselineCaptured = false;
        scriptedCleanupStableFrames = 0;
        scriptedCleanupWaitFrames = 0;
        scriptedQuitRequested = false;
        scriptedPassLogged = false;
        scriptedCertificationDiagnostic = "scenario running";
        scriptedScenario.Start(cycles);
    }

    void CaptureScriptedBaselineIfReady(app::EngineContext& engine) {
        const auto scenario = scriptedScenario.Snapshot();
        if (scriptedBaselineCaptured || scenario.state != ScriptedScenarioState::DetachRequested ||
            scenario.completedCycles != 0) {
            return;
        }

        resourceSnapshot = engine.rhiDevice->CaptureResourceLeakReport();
        baselineResourceCount = ResourceCount(resourceSnapshot);
        descriptorSnapshot = engine.rhiDevice->CaptureDescriptorHeapDiagnostics();
        baselineDescriptorSnapshot = descriptorSnapshot;
        scriptedBaselineCaptured = true;
        scriptedCertificationDiagnostic = "warmup baseline captured; scenario running";
    }

    [[nodiscard]] auto ScriptedCleanupStatus() const -> std::string {
        std::string status =
            "viewports=" + std::to_string(ImGui::GetPlatformIO().Viewports.Size) +
            " collectedTargets=" + std::to_string(lastCollectedTargets.size()) +
            " auxWindows=" + std::to_string(supplementalDiagnostics.liveAuxiliaryWindows) +
            " retiringWindows=" + std::to_string(supplementalDiagnostics.retiringWindowLeases) +
            " auxTargets=" +
            std::to_string(supplementalDiagnostics.liveAuxiliaryPresentationTargets) +
            " unreleasedTargets=" +
            std::to_string(supplementalDiagnostics.unreleasedRetiringTargets) +
            " retirementTickets=" +
            std::to_string(supplementalDiagnostics.pendingRetirementTickets) +
            " faults=" + std::to_string(supplementalDiagnostics.queuedFaults) +
            " stickyFatal=" + std::string(supplementalDiagnostics.stickyFatalError ? "yes" : "no") +
            " resources=" + std::to_string(ResourceCount(resourceSnapshot)) + "/" +
            std::to_string(baselineResourceCount);
        if (descriptorSnapshot.supported) {
            status +=
                " viewDescriptors=" + std::to_string(descriptorSnapshot.viewDescriptors.liveCount) +
                "/" + std::to_string(baselineDescriptorSnapshot.viewDescriptors.liveCount) +
                " samplerDescriptors=" +
                std::to_string(descriptorSnapshot.samplerDescriptors.liveCount) + "/" +
                std::to_string(baselineDescriptorSnapshot.samplerDescriptors.liveCount);
        }
        return status;
    }

    [[nodiscard]] auto UpdateScriptedCertification(app::EngineContext& engine) -> Result<void> {
        if (!scriptedScenario.IsComplete()) {
            scriptedCleanupStableFrames = 0;
            scriptedCleanupWaitFrames = 0;
            return Result<void>::Ok();
        }

        if (scriptedCleanupWaitFrames <= kScriptedCleanupTimeoutFrames) {
            ++scriptedCleanupWaitFrames;
        }
        auto refreshed = RefreshDiagnostics(engine, true);
        if (refreshed.IsErr()) {
            return refreshed;
        }
        const bool viewportsClean = ImGui::GetPlatformIO().Viewports.Size == 1;
        const bool supplementalClean =
            supplementalDiagnostics.liveAuxiliaryWindows == 0 &&
            supplementalDiagnostics.liveAuxiliaryPresentationTargets == 0 &&
            supplementalDiagnostics.retiringWindowLeases == 0 &&
            supplementalDiagnostics.pendingRetirementTickets == 0 &&
            supplementalDiagnostics.unreleasedRetiringTargets == 0 &&
            supplementalDiagnostics.queuedFaults == 0 && !supplementalDiagnostics.stickyFatalError;
        const bool targetsClean = lastCollectedTargets.empty();
        const bool resourcesClean = ResourceCount(resourceSnapshot) == baselineResourceCount;
        const bool descriptorsClean =
            DescriptorLiveCountsMatch(baselineDescriptorSnapshot, descriptorSnapshot);
        const bool clean = scriptedBaselineCaptured && viewportsClean && supplementalClean &&
                           targetsClean && resourcesClean && descriptorsClean;
        if (clean) {
            if (scriptedCleanupStableFrames < kScriptedCleanupStableFrames) {
                ++scriptedCleanupStableFrames;
            }
            scriptedCertificationDiagnostic =
                "baseline restored; proving stability across consecutive frames";
        } else {
            scriptedCleanupStableFrames = 0;
            scriptedCertificationDiagnostic = "waiting for baseline: " + ScriptedCleanupStatus();
        }

        if (scriptedCleanupStableFrames >= kScriptedCleanupStableFrames) {
            scriptedCertificationDiagnostic =
                "passed: lifecycle and live resource baselines are stable";
            if (!scriptedPassLogged) {
                const auto scenario = scriptedScenario.Snapshot();
                DUCT_LOG_INFO(
                    kLogCategory,
                    "Scripted certification passed: cycles=%u resources=%llu auxWindows=0 "
                    "auxTargets=0 retirementTickets=0",
                    scenario.completedCycles,
                    static_cast<unsigned long long>(ResourceCount(resourceSnapshot)));
                scriptedPassLogged = true;
            }
            if (options.quitWhenScriptCompletes && !scriptedQuitRequested &&
                engine.applicationControl != nullptr) {
                scriptedQuitRequested = true;
                engine.applicationControl->RequestQuit();
            }
            return Result<void>::Ok();
        }
        if (scriptedCleanupWaitFrames > kScriptedCleanupTimeoutFrames) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Scripted detach/redock completed but lifecycle state did not "
                                     "return to baseline: " +
                                         ScriptedCleanupStatus(),
                                     ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }

    void DrawDiagnostics(app::EngineContext& engine, ImGuiID dockspaceId) {
        const ImGuiViewport* mainViewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowViewport(mainViewport->ID);
        ImGui::SetNextWindowPos(
            ImVec2{mainViewport->WorkPos.x + 12.0F, mainViewport->WorkPos.y + 12.0F},
            ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2{460.0F, 0.0F}, ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.94F);
        constexpr ImGuiWindowFlags kFlags =
            ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings;
        if (!ImGui::Begin("Multi-Window Diagnostics", nullptr, kFlags)) {
            ImGui::End();
            return;
        }

        const auto lastGpu = engine.rhiDevice->GetLastSubmittedGpuProgress();
        const auto completedGpu = engine.rhiDevice->GetCompletedGpuProgress();
        const std::size_t resourceCount = ResourceCount(resourceSnapshot);
        const bool baselineCaptured = manualBaselineCaptured || scriptedBaselineCaptured;
        ImGui::Text("backend: %s", rhi::BackendName(engine.rhiDevice->GetBackend()));
        ImGui::Text("policy: Required / CrossWindowDrag");
        ImGui::Text("ImGui platform viewports: %d", ImGui::GetPlatformIO().Viewports.Size);
        ImGui::Text("supplemental targets: %zu", lastCollectedTargets.size());
        ImGui::Text("primary WindowId: %u:%u", engine.primaryWindowId.index,
                    engine.primaryWindowId.generation);
        ImGui::Text("primary target: %u:%u", engine.primaryPresentationTarget.index,
                    engine.primaryPresentationTarget.generation);
        ImGui::Text("GPU progress submitted/completed: %llu / %llu",
                    static_cast<unsigned long long>(lastGpu.value),
                    static_cast<unsigned long long>(completedGpu.value));
        ImGui::Text("last supplemental common progress: %llu",
                    static_cast<unsigned long long>(lastSubmittedProgress.value));
        ImGui::Text("reports submitted/inactive: %llu / %llu",
                    static_cast<unsigned long long>(submittedReportCount),
                    static_cast<unsigned long long>(inactiveReportCount));
        ImGui::Text("explicit lifecycle drains: %llu",
                    static_cast<unsigned long long>(lifecycleDrainCount));
        ImGui::Text("last presented/present-failed: %u / %u", lastPresentedCount,
                    lastPresentFailureCount);
        ImGui::Text("last unavailable/acquire-failed: %u / %u", lastUnavailableCount,
                    lastAcquireFailureCount);
        if (baselineCaptured) {
            ImGui::Text("tracked RHI resources: %zu (baseline %llu)", resourceCount,
                        static_cast<unsigned long long>(baselineResourceCount));
        } else {
            ImGui::Text("tracked RHI resources: %zu (baseline warming up)", resourceCount);
        }
        ImGui::Text("aux Windows live/retiring: %zu / %zu",
                    supplementalDiagnostics.liveAuxiliaryWindows,
                    supplementalDiagnostics.retiringWindowLeases);
        ImGui::Text("aux targets live/unreleased: %zu / %zu",
                    supplementalDiagnostics.liveAuxiliaryPresentationTargets,
                    supplementalDiagnostics.unreleasedRetiringTargets);
        ImGui::Text("retirement tickets/faults: %zu / %zu",
                    supplementalDiagnostics.pendingRetirementTickets,
                    supplementalDiagnostics.queuedFaults);
        ImGui::Text("managed/fault budgets: %u / %u",
                    supplementalDiagnostics.managedAuxiliaryWindowBudget,
                    supplementalDiagnostics.faultQueueBudget);
        ImGui::Text("sticky backend fault: %s",
                    supplementalDiagnostics.stickyFatalError ? "yes" : "no");
        if (descriptorSnapshot.supported) {
            if (baselineCaptured) {
                ImGui::Text("view descriptors live/baseline/high: %u / %u / %u",
                            descriptorSnapshot.viewDescriptors.liveCount,
                            baselineDescriptorSnapshot.viewDescriptors.liveCount,
                            descriptorSnapshot.viewDescriptors.highWaterMark);
                ImGui::Text("sampler descriptors live/baseline/high: %u / %u / %u",
                            descriptorSnapshot.samplerDescriptors.liveCount,
                            baselineDescriptorSnapshot.samplerDescriptors.liveCount,
                            descriptorSnapshot.samplerDescriptors.highWaterMark);
            } else {
                ImGui::Text("view descriptors live/high: %u / %u (baseline warming up)",
                            descriptorSnapshot.viewDescriptors.liveCount,
                            descriptorSnapshot.viewDescriptors.highWaterMark);
                ImGui::Text("sampler descriptors live/high: %u / %u (baseline warming up)",
                            descriptorSnapshot.samplerDescriptors.liveCount,
                            descriptorSnapshot.samplerDescriptors.highWaterMark);
            }
        }

        ImGui::SeparatorText("Viewport and target identities");
        const ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
        for (int index = 0; index < platformIo.Viewports.Size; ++index) {
            const ImGuiViewport* viewport = platformIo.Viewports[index];
            ImGui::BulletText("viewport=%08X dpi=%.2f pos=(%.0f,%.0f) size=(%.0f,%.0f) native=%s",
                              viewport->ID, viewport->DpiScale, viewport->Pos.x, viewport->Pos.y,
                              viewport->Size.x, viewport->Size.y,
                              viewport->PlatformHandle != nullptr ? "yes" : "no");
        }
        for (const auto target : lastCollectedTargets) {
            auto info = engine.rhiDevice->GetPresentationTargetInfo(target);
            if (info.IsErr()) {
                ImGui::BulletText("target=%u:%u query failed: %s", target.index, target.generation,
                                  std::string(info.GetError().Message()).c_str());
                continue;
            }
            ImGui::BulletText("target=%u:%u WindowId=%u:%u extent=%ux%u format=%s", target.index,
                              target.generation, info.Unwrap().windowId.index,
                              info.Unwrap().windowId.generation, info.Unwrap().width,
                              info.Unwrap().height, FormatName(info.Unwrap().colorFormat));
        }

        ImGui::SeparatorText("Scripted detach / redock");
        const auto scenario = scriptedScenario.Snapshot();
        ImGui::Text("state: %s", ScriptedScenarioStateName(scenario.state));
        ImGui::Text("cycles: %u / %u", scenario.completedCycles, scenario.requestedCycles);
        ImGui::TextWrapped("diagnostic: %.*s", static_cast<int>(scenario.diagnostic.size()),
                           scenario.diagnostic.data());
        ImGui::TextWrapped("certification: %s", scriptedCertificationDiagnostic.c_str());
        ImGui::Text("cleanup stability: %u / %u", scriptedCleanupStableFrames,
                    kScriptedCleanupStableFrames);
        if (ImGui::Button("Run 1 cycle")) {
            StartScriptedScenario(1);
        }
        ImGui::SameLine();
        if (ImGui::Button("Run 10 cycles")) {
            StartScriptedScenario(10);
        }
        ImGui::SameLine();
        if (ImGui::Button("Run 100 cycles")) {
            StartScriptedScenario(100);
        }
        if (ImGui::Button("Stop scripted mode")) {
            scriptedScenario.Stop();
            scriptedCertificationDiagnostic = "stopped";
        }
        ImGui::SameLine();
        if (ImGui::Button("Restore initial dock layout")) {
            initialDockLayoutBuilt = false;
            toolWindowsOpen = {true, true, true};
            BuildInitialDockLayout(dockspaceId, *mainViewport);
        }

        ImGui::SeparatorText("Tool windows");
        ImGui::Checkbox("Hierarchy open", &toolWindowsOpen[0]);
        ImGui::SameLine();
        ImGui::Checkbox("Inspector open", &toolWindowsOpen[1]);
        ImGui::SameLine();
        ImGui::Checkbox("Metrics open", &toolWindowsOpen[2]);

        ImGui::SeparatorText("One-shot failure injection");
        auto pending =
            imgui_backend::detail::ImGuiBackendFaultInjectionAccess::PendingOneShot(imgui);
        if (pending.IsErr()) {
            runtimeDiagnostic = std::string(pending.GetError().Message());
            ImGui::TextUnformatted("state query failed");
        } else if (pending.Unwrap().has_value()) {
            ImGui::Text("armed stage: %s", FaultStageName(*pending.Unwrap()));
        } else {
            ImGui::TextUnformatted("armed stage: none");
        }
        ImGui::TextWrapped("status: %s", injectionDiagnostic.c_str());
        if (ImGui::Button("Inject target creation")) {
            TryArmFailureInjection(MultiWindowLabFailureInjection::PresentationTargetCreate);
        }
        ImGui::SameLine();
        if (ImGui::Button("Inject resize")) {
            TryArmFailureInjection(MultiWindowLabFailureInjection::Resize);
        }
        if (ImGui::Button("Inject present")) {
            TryArmFailureInjection(MultiWindowLabFailureInjection::Present);
        }
        ImGui::SameLine();
        if (ImGui::Button("Inject release")) {
            TryArmFailureInjection(MultiWindowLabFailureInjection::Release);
        }

        ImGui::SeparatorText("Recovered supplemental faults");
        if (faultDiagnostics.empty()) {
            ImGui::TextUnformatted("none");
        } else {
            for (const auto& fault : faultDiagnostics) {
                ImGui::BulletText("%s", fault.c_str());
            }
        }
        if (!runtimeDiagnostic.empty()) {
            ImGui::TextWrapped("runtime diagnostic: %s", runtimeDiagnostic.c_str());
        }
        ImGui::End();
    }

    [[nodiscard]] auto Draw(app::EngineContext& engine) -> Result<void> {
        ImGuiViewport* mainViewport = ImGui::GetMainViewport();
        const ImGuiID dockspaceId =
            ImGui::DockSpaceOverViewport(0, mainViewport, ImGuiDockNodeFlags_PassthruCentralNode);
        BuildInitialDockLayout(dockspaceId, *mainViewport);

        if (scriptedScenario.Snapshot().state != ScriptedScenarioState::Disabled) {
            toolWindowsOpen[1] = true;
        }
        DrawHierarchy();
        DrawInspector();
        DrawMetrics();

        auto scripted = scriptedScenario.Tick(dockspaceId, mainViewport->Pos.x, mainViewport->Pos.y,
                                              mainViewport->Size.x, mainViewport->Size.y);
        if (scripted.IsErr()) {
            runtimeDiagnostic = std::string(scripted.GetError().Message());
            return scripted;
        }
        CaptureScriptedBaselineIfReady(engine);
        auto certification = UpdateScriptedCertification(engine);
        if (certification.IsErr()) {
            runtimeDiagnostic = std::string(certification.GetError().Message());
            return certification;
        }
        auto refreshed = RefreshDiagnostics(engine);
        if (refreshed.IsErr()) {
            runtimeDiagnostic = std::string(refreshed.GetError().Message());
            return refreshed;
        }
        CaptureManualBaselineIfReady(engine);
        DrawDiagnostics(engine, dockspaceId);
        return Result<void>::Ok();
    }

    void RecordFaults(std::vector<imgui_backend::SupplementalPresentationFault> faults) {
        for (auto& fault : faults) {
            std::string text = FaultStageName(fault.stage);
            if (fault.windowId.has_value()) {
                text += " window=" + std::to_string(fault.windowId->index) + ":" +
                        std::to_string(fault.windowId->generation);
            }
            if (fault.presentationTarget.has_value()) {
                text += " target=" + std::to_string(fault.presentationTarget->index) + ":" +
                        std::to_string(fault.presentationTarget->generation);
            }
            text += " - " + std::string(fault.failure.Message());
            if (faultDiagnostics.size() >= kMaximumDiagnosticFaults) {
                faultDiagnostics.pop_front();
            }
            faultDiagnostics.push_back(std::move(text));
            injectionDiagnostic = std::string("observed: ") + FaultStageName(fault.stage);
        }
    }

    [[nodiscard]] auto DiscardFinalizedUiFrame() -> Result<void> {
        if (!finalizedUiFrame.has_value()) {
            return Result<void>::Ok();
        }
        auto discarded = imgui.DiscardFinalizedFrame(*finalizedUiFrame);
        finalizedUiFrame.reset();
        return discarded;
    }
};

MultiWindowLabRenderPath::MultiWindowLabRenderPath() noexcept = default;
MultiWindowLabRenderPath::~MultiWindowLabRenderPath() = default;

auto MultiWindowLabRenderPath::Create(app::EngineContext& context, const std::string& shaderDir,
                                      MultiWindowLabOptions options)
    -> Result<std::unique_ptr<MultiWindowLabRenderPath>> {
    auto valid = ValidateContext(context);
    if (valid.IsErr()) {
        return Result<std::unique_ptr<MultiWindowLabRenderPath>>::Err(std::move(valid).TakeError());
    }
    auto policy = context.platform->GetPointerRoutingPolicy();
    if (policy.IsErr()) {
        return Result<std::unique_ptr<MultiWindowLabRenderPath>>::Err(
            std::move(policy).TakeError());
    }
    if (policy.Unwrap() != platform::PointerRoutingPolicy::CrossWindowDrag) {
        return Result<std::unique_ptr<MultiWindowLabRenderPath>>::Err(
            ErrorCode::InvalidData,
            "MultiWindowLab requires creation-time CrossWindowDrag pointer routing",
            ErrorSubsystem::Editor);
    }

    auto path = std::make_unique<MultiWindowLabRenderPath>();
    path->impl_ = std::make_unique<Impl>();
    path->impl_->options = options;
    path->impl_->shaderDir = shaderDir;
    auto lifecycle = render::RenderFrameLifecycle::Create(render::RenderFrameLifecycleDesc{
        .framesInFlight =
            render::FramesInFlightConfig{.maxFramesInFlight = kFramesInFlight, .cpuSubmitLead = 1},
        .backPressurePolicy = render::FrameBackPressurePolicy::WaitForRetirement,
        .ownerThreadPolicy = render::OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kRenderOwner,
        .retirementWaiter = &path->impl_->retirementWaiter,
    });
    if (lifecycle.IsErr()) {
        return duct::PropagateError(std::move(lifecycle).TakeError(),
                                    "MultiWindowLab frame lifecycle creation");
    }
    path->impl_->lifecycle = std::move(lifecycle).Unwrap();
    auto registered = path->impl_->lifecycle->RegisterRetirementSubscriber(path.get());
    if (registered.IsErr()) {
        return duct::PropagateError(std::move(registered).TakeError(),
                                    "MultiWindowLab UI retirement subscription");
    }
    path->impl_->retirementSubscriberRegistered = true;
    return Result<std::unique_ptr<MultiWindowLabRenderPath>>::Ok(std::move(path));
}

auto MultiWindowLabRenderPath::Name() const noexcept -> std::string_view {
    return "multi_window_lab";
}

auto MultiWindowLabRenderPath::Tick(app::EngineContext& engine) -> Result<void> {
    auto initialized = impl_->EnsureInitialized(engine);
    if (initialized.IsErr()) {
        return initialized;
    }
    if (impl_->finalizedUiFrame.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "MultiWindowLab entered Tick with an unconsumed UI frame",
                                 ErrorSubsystem::Editor);
    }

    auto lifecycleDrain = impl_->ServiceLifecycleRetirementSafePoint();
    if (lifecycleDrain.IsErr()) {
        return lifecycleDrain;
    }

    const auto now = std::chrono::steady_clock::now();
    float deltaSeconds = 1.0F / 60.0F;
    if (impl_->haveLastTick) {
        deltaSeconds = std::chrono::duration<float>(now - impl_->lastTick).count();
        if (!(deltaSeconds > 0.0F)) {
            deltaSeconds = 1.0F / 60.0F;
        }
    }
    impl_->lastTick = now;
    impl_->haveLastTick = true;
    ++impl_->frameCount;
    impl_->frameTimesMs.push_back(deltaSeconds * 1000.0F);
    if (impl_->frameTimesMs.size() > kFrameTimeSampleCount) {
        impl_->frameTimesMs.erase(impl_->frameTimesMs.begin());
    }

    auto begin = impl_->imgui.BeginFrame(*engine.window, deltaSeconds);
    if (begin.IsErr()) {
        return Result<void>::Err(std::move(begin).TakeError());
    }
    ImGuiFrameScope frame{impl_->imgui, *engine.window, begin.Unwrap()};
    auto draw = impl_->Draw(engine);
    if (draw.IsErr()) {
        return draw;
    }
    auto finalized = frame.End();
    if (finalized.IsErr()) {
        return Result<void>::Err(std::move(finalized).TakeError());
    }
    impl_->finalizedUiFrame = finalized.Unwrap();
    return Result<void>::Ok();
}

auto MultiWindowLabRenderPath::BuildFrameGraph(app::RenderPathFrameContext& context)
    -> Result<void> {
    if (!impl_->imguiInitialized || !impl_->finalizedUiFrame.has_value() ||
        !impl_->activeFrameResource.has_value() || impl_->activeSerial.value == 0) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "MultiWindowLab frame graph requires initialized UI and bound lifecycle frame",
            ErrorSubsystem::Editor);
    }
    if (!context.renderFrameResource.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "MultiWindowLab requires an RHI frame resource context",
                                 ErrorSubsystem::Editor);
    }
    const auto rhiFrame = *context.renderFrameResource;
    auto built = impl_->imgui.BuildMultiViewportFrameGraph(
        context.frameGraph, context.acquiredPresentationTargets,
        rhi::FrameResourceContext{
            .frameSlot = rhiFrame.frameSlot,
            .framesInFlight = rhiFrame.framesInFlight,
            .frameSerial = rhiFrame.frameSerial,
        },
        impl_->activeSerial.value, *impl_->finalizedUiFrame,
        rhi::ClearColor{0.012F, 0.014F, 0.018F, 1.0F});
    impl_->finalizedUiFrame.reset();
    return built;
}

void MultiWindowLabRenderPath::OnFramebufferResized(app::EngineContext&, std::uint32_t,
                                                    std::uint32_t) {}

void MultiWindowLabRenderPath::Shutdown(app::RenderPathShutdownContext context) {
    if (impl_->activeToken.has_value()) {
        auto aborted = AbortRenderFrame(render::RenderFrameAbortReason::Shutdown);
        if (aborted.IsErr()) {
            DUCT_LOG_FATAL(kLogCategory, "active frame shutdown failed: %s",
                           std::string(aborted.GetError().Message()).c_str());
            std::terminate();
        }
    }
    if (impl_->lifecycle.has_value()) {
        const bool deviceLost =
            impl_->lifecycle->State() == render::RenderFrameLifecycleState::DeviceLost;
        if (deviceLost) {
            auto abandoned = impl_->lifecycle->AbandonDeviceLostFrames();
            if (abandoned.IsErr()) {
                DUCT_LOG_FATAL(kLogCategory, "device-lost frame abandonment failed: %s",
                               std::string(abandoned.GetError().Message()).c_str());
                std::terminate();
            }
            DUCT_LOG_WARN(kLogCategory,
                          "Device-lost shutdown abandoned untrackable frame slots; no GPU "
                          "retirement was fabricated");
        } else {
            impl_->retirementWaiter.SetDevice(context.engine.rhiDevice);
            auto drained = impl_->lifecycle->DrainInFlightFrames();
            if (drained.IsErr()) {
                DUCT_LOG_FATAL(kLogCategory, "frame drain failed: %s",
                               std::string(drained.GetError().Message()).c_str());
                std::terminate();
            }
        }
        if (impl_->retirementSubscriberRegistered) {
            auto unregistered = impl_->lifecycle->UnregisterRetirementSubscriber(this);
            if (unregistered.IsErr()) {
                DUCT_LOG_FATAL(kLogCategory, "retirement unsubscribe failed: %s",
                               std::string(unregistered.GetError().Message()).c_str());
                std::terminate();
            }
            impl_->retirementSubscriberRegistered = false;
        }
    }
    auto discarded = impl_->DiscardFinalizedUiFrame();
    if (discarded.IsErr()) {
        DUCT_LOG_FATAL(kLogCategory, "finalized UI frame discard failed: %s",
                       std::string(discarded.GetError().Message()).c_str());
        std::terminate();
    }
    if (impl_->imguiInitialized) {
        impl_->imgui.Shutdown();
        impl_->imguiInitialized = false;
    }
    impl_->retirementWaiter.Reset();
    impl_->lifecycle.reset();
    DUCT_LOG_INFO(kLogCategory, "Multi-window lab shut down after lifecycle terminalization");
}

auto MultiWindowLabRenderPath::HandleEvent(app::EngineContext&, const platform::Event& event)
    -> Result<app::EventRouteResult> {
    if (!impl_->imguiInitialized) {
        return Result<app::EventRouteResult>::Ok(app::EventRouteResult::PassThrough);
    }
    auto processed = impl_->imgui.ProcessEvent(event);
    if (processed.IsErr()) {
        return Result<app::EventRouteResult>::Err(std::move(processed).TakeError());
    }
    switch (event.type) {
    case platform::EventType::Quit:
    case platform::EventType::WindowClose:
    case platform::EventType::WindowFramebufferResize:
        return Result<app::EventRouteResult>::Ok(app::EventRouteResult::PassThrough);
    default:
        break;
    }
    auto capture = impl_->imgui.InputCaptureState();
    if (capture.IsErr()) {
        return Result<app::EventRouteResult>::Err(std::move(capture).TakeError());
    }
    const auto state = capture.Unwrap();
    return Result<app::EventRouteResult>::Ok(state.wantCaptureMouse || state.wantCaptureKeyboard ||
                                                     state.wantTextInput
                                                 ? app::EventRouteResult::Consumed
                                                 : app::EventRouteResult::PassThrough);
}

auto MultiWindowLabRenderPath::OnCloseRequested(app::EngineContext&) -> Result<app::CloseDecision> {
    return Result<app::CloseDecision>::Ok(app::CloseDecision::Proceed);
}

bool MultiWindowLabRenderPath::OwnsSupplementalWindow(platform::WindowId window) const noexcept {
    return impl_->imguiInitialized && impl_->imgui.OwnsSupplementalWindow(window);
}

auto MultiWindowLabRenderPath::CollectPresentationTargets(app::EngineContext&)
    -> Result<std::vector<rhi::PresentationTargetHandle>> {
    if (!impl_->imguiInitialized) {
        return Result<std::vector<rhi::PresentationTargetHandle>>::Err(
            ErrorCode::NotInitialized, "MultiWindowLab UI backend is not initialized",
            ErrorSubsystem::Editor);
    }
    auto targets = impl_->imgui.CollectSupplementalPresentationTargets();
    if (targets.IsErr()) {
        return targets;
    }
    impl_->lastCollectedTargets = targets.Unwrap();
    return targets;
}

auto MultiWindowLabRenderPath::OnSupplementalPresentationFrameResult(
    app::EngineContext&, const app::SupplementalPresentationFrameResult& result) -> Result<void> {
    auto processed = std::visit(
        [this](const auto& report) -> Result<void> {
            using Report = std::decay_t<decltype(report)>;
            imgui_backend::SupplementalPresentationFrameReportView view;
            view.unavailable = report.unavailable;
            view.failedAcquires = report.failedAcquires;
            impl_->lastUnavailableCount = static_cast<std::uint32_t>(report.unavailable.size());
            impl_->lastAcquireFailureCount =
                static_cast<std::uint32_t>(report.failedAcquires.size());
            impl_->lastPresentedCount = 0;
            impl_->lastPresentFailureCount = 0;
            if constexpr (std::is_same_v<Report, app::SupplementalPresentationSubmittedResult>) {
                view.progress = report.progress;
                view.outcomes = report.outcomes;
                view.submitted = true;
                impl_->lastSubmittedProgress = report.progress;
                ++impl_->submittedReportCount;
                for (const auto& outcome : report.outcomes) {
                    if (std::holds_alternative<rhi::PresentedTarget>(outcome)) {
                        ++impl_->lastPresentedCount;
                    } else {
                        ++impl_->lastPresentFailureCount;
                    }
                }
            } else {
                view.submitted = false;
                ++impl_->inactiveReportCount;
                impl_->finalizedUiFrame.reset();
            }
            return impl_->imgui.ProcessSupplementalPresentationFrameReport(view);
        },
        result);
    if (processed.IsErr()) {
        return processed;
    }
    auto faults = impl_->imgui.TakeSupplementalPresentationFaults();
    if (faults.IsErr()) {
        return Result<void>::Err(std::move(faults).TakeError());
    }
    impl_->RecordFaults(std::move(faults).Unwrap());
    return Result<void>::Ok();
}

auto MultiWindowLabRenderPath::BeginRenderFrame(app::EngineContext& engine) -> Result<void> {
    if (!impl_->lifecycle.has_value() || impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "MultiWindowLab lifecycle is unavailable or already active",
                                 ErrorSubsystem::Editor);
    }
    impl_->retirementWaiter.SetDevice(engine.rhiDevice);
    impl_->activeFrameResource.reset();
    auto outputs = BuildPrimaryOutputSet(engine);
    if (outputs.IsErr()) {
        return Result<void>::Err(std::move(outputs).TakeError());
    }
    auto token = impl_->lifecycle->BeginFrame(render::RenderFrameBeginDesc{
        .kind = render::RenderFrameKind::UiOnly,
        .ownerToken = kRenderOwner,
        .outputSet = std::move(outputs).Unwrap(),
    });
    if (token.IsErr()) {
        return Result<void>::Err(std::move(token).TakeError());
    }
    impl_->activeToken = std::move(token).Unwrap();
    auto serial = impl_->activeToken->GetFrameSerial();
    if (serial.IsErr()) {
        impl_->activeToken.reset();
        return Result<void>::Err(std::move(serial).TakeError());
    }
    impl_->activeSerial = serial.Unwrap();
    return Result<void>::Ok();
}

auto MultiWindowLabRenderPath::BindFrameResourceContext(app::RenderFrameResourceContext context)
    -> Result<void> {
    auto valid = app::ValidateRenderFrameResourceBinding(app::RenderFrameResourceBindingDesc{
        .ownerName = "MultiWindowLab",
        .activeToken = impl_->activeToken.has_value() ? &*impl_->activeToken : nullptr,
        .expectedFramesInFlight = kFramesInFlight,
        .context = context,
    });
    if (valid.IsErr()) {
        return valid;
    }
    impl_->activeFrameResource = context;
    return Result<void>::Ok();
}

auto MultiWindowLabRenderPath::AcquireFrameOutputs(app::EngineContext&) -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "MultiWindowLab AcquireOutputs has no active frame",
                                 ErrorSubsystem::Editor);
    }
    return impl_->lifecycle->AcquireOutputs(*impl_->activeToken);
}

auto MultiWindowLabRenderPath::BeginFrameGraphBuild(app::EngineContext&) -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "MultiWindowLab BeginGraphBuild has no active frame",
                                 ErrorSubsystem::Editor);
    }
    return impl_->lifecycle->BeginGraphBuild(*impl_->activeToken);
}

auto MultiWindowLabRenderPath::AbortRenderFrame(render::RenderFrameAbortReason reason)
    -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Ok();
    }
    std::optional<Error> rootFailure;
    auto discard = impl_->DiscardFinalizedUiFrame();
    if (discard.IsErr()) {
        rootFailure = std::move(discard).TakeError();
    }
    auto abort = impl_->lifecycle->Abort(*impl_->activeToken, reason);
    if (abort.IsErr()) {
        if (rootFailure.has_value()) {
            *rootFailure = std::move(*rootFailure).WithRelated(std::move(abort).TakeError());
        } else {
            rootFailure = std::move(abort).TakeError();
        }
    }
    auto retire = impl_->lifecycle->RetireFrame(impl_->activeSerial);
    if (retire.IsErr()) {
        if (rootFailure.has_value()) {
            *rootFailure = std::move(*rootFailure).WithRelated(std::move(retire).TakeError());
        } else {
            rootFailure = std::move(retire).TakeError();
        }
    }
    auto canceled = impl_->lifecycle->CancelUnsubmittedFrame(impl_->activeSerial);
    if (canceled.IsErr()) {
        if (rootFailure.has_value()) {
            *rootFailure = std::move(*rootFailure).WithRelated(std::move(canceled).TakeError());
        } else {
            rootFailure = std::move(canceled).TakeError();
        }
    }
    impl_->activeToken.reset();
    impl_->activeFrameResource.reset();
    if (rootFailure.has_value()) {
        return Result<void>::Err(std::move(*rootFailure));
    }
    return Result<void>::Ok();
}

auto MultiWindowLabRenderPath::AbortPreparedRenderFrameWithoutGpuWork(
    render::RenderFrameAbortReason) -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Ok();
    }
    std::vector<Error> cleanupFailures;
    auto discarded = impl_->DiscardFinalizedUiFrame();
    if (discarded.IsErr()) {
        cleanupFailures.push_back(std::move(discarded).TakeError());
    }
    auto cleanup = app::detail::CompletePreparedRenderFrameAbort(
        *impl_->lifecycle, impl_->activeSerial, std::move(cleanupFailures), "MultiWindowLab");
    impl_->activeToken.reset();
    impl_->activeFrameResource.reset();
    return cleanup;
}

auto MultiWindowLabRenderPath::NotifySubmittedRenderFrameDeviceLost(std::string_view message)
    -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Ok();
    }
    auto notified = impl_->lifecycle->NotifyDeviceLost(std::string(message));
    impl_->activeToken.reset();
    impl_->activeFrameResource.reset();
    impl_->finalizedUiFrame.reset();
    return notified;
}

auto MultiWindowLabRenderPath::PrepareRenderFrameSubmission() -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "MultiWindowLab PrepareSubmission has no active frame",
                                 ErrorSubsystem::Editor);
    }
    return impl_->lifecycle->PrepareSubmission(*impl_->activeToken);
}

auto MultiWindowLabRenderPath::ConfirmRenderFrameGpuSubmission() -> Result<void> {
    return impl_->lifecycle->ConfirmGpuSubmission(impl_->activeSerial);
}

auto MultiWindowLabRenderPath::PresentRenderFrame() -> Result<void> {
    return impl_->lifecycle->Present();
}

auto MultiWindowLabRenderPath::RetireRenderFrame() -> Result<void> {
    if (!impl_->activeFrameResource.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "MultiWindowLab RetireFrame has no RHI frame resource",
                                 ErrorSubsystem::Editor);
    }
    const auto frameResource = *impl_->activeFrameResource;
    auto retired = impl_->lifecycle->RetireFrame(impl_->activeSerial);
    auto tracked = impl_->retirementWaiter.TrackSubmittedFrame(impl_->activeSerial, frameResource);
    impl_->activeToken.reset();
    impl_->activeFrameResource.reset();
    if (retired.IsErr()) {
        return retired;
    }
    return tracked;
}

auto MultiWindowLabRenderPath::CurrentRenderFrameSlot() const -> Result<std::uint32_t> {
    if (!impl_->activeToken.has_value() || !impl_->activeFrameResource.has_value()) {
        return Result<std::uint32_t>::Err(
            ErrorCode::InvalidState,
            "MultiWindowLab current frame slot requires an active bound lifecycle frame",
            ErrorSubsystem::Editor);
    }
    return Result<std::uint32_t>::Ok(impl_->activeFrameResource->frameSlot);
}

void MultiWindowLabRenderPath::OnFrameSlotRetired(render::RenderFrameSlot,
                                                  render::RenderFrameSerial serial) {
    if (serial.value == 0) {
        std::terminate();
    }
    if (impl_->imguiInitialized) {
        impl_->imgui.NotifyRenderFrameRetired(serial.value);
    }
}

void MultiWindowLabRenderPath::OnFrameSlotCanceled(render::RenderFrameSlot,
                                                   render::RenderFrameSerial serial) {
    if (serial.value == 0) {
        std::terminate();
    }
    if (impl_->imguiInitialized) {
        impl_->imgui.NotifyRenderFrameCanceled(serial.value);
    }
}

auto MultiWindowLabModeName(MultiWindowLabMode mode) noexcept -> const char* {
    switch (mode) {
    case MultiWindowLabMode::Manual:
        return "manual";
    case MultiWindowLabMode::Scripted:
        return "scripted";
    }
    return "unknown";
}

auto MultiWindowLabFailureInjectionName(MultiWindowLabFailureInjection injection) noexcept -> const
    char* {
    switch (injection) {
    case MultiWindowLabFailureInjection::None:
        return "none";
    case MultiWindowLabFailureInjection::PresentationTargetCreate:
        return "create-target";
    case MultiWindowLabFailureInjection::Resize:
        return "resize";
    case MultiWindowLabFailureInjection::Present:
        return "present";
    case MultiWindowLabFailureInjection::Release:
        return "release";
    }
    return "unknown";
}

} // namespace duct::multi_window_lab
