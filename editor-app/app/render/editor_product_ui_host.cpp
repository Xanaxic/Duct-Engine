#include "editor_product_ui_host.h"

#include "editor_product_ui_backend.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/error_code.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"

#include <cmath>
#include <exception>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto IsUsableState(EditorUiHostState state) noexcept -> bool {
    return state == EditorUiHostState::Ready || state == EditorUiHostState::FrameActive;
}

[[nodiscard]] auto StateName(EditorUiHostState state) noexcept -> const char* {
    switch (state) {
    case EditorUiHostState::Cold:
        return "Cold";
    case EditorUiHostState::Ready:
        return "Ready";
    case EditorUiHostState::FrameActive:
        return "FrameActive";
    case EditorUiHostState::RebuildPending:
        return "RebuildPending";
    case EditorUiHostState::Failed:
        return "Failed";
    case EditorUiHostState::Destroyed:
        return "Destroyed";
    }
    return "Unknown";
}

} // namespace

auto detail::ShouldRequestEditorUiScaleRebuild(float currentDisplayScale, float currentUserScale,
                                               float requestedUserScale,
                                               std::optional<float> notifiedDisplayScale)
    -> Result<bool> {
    if (!std::isfinite(currentDisplayScale) || currentDisplayScale <= 0.0F ||
        currentDisplayScale > 8.0F || !std::isfinite(currentUserScale) ||
        currentUserScale <= 0.0F || currentUserScale > 8.0F || !std::isfinite(requestedUserScale) ||
        requestedUserScale <= 0.0F || requestedUserScale > 8.0F ||
        (notifiedDisplayScale.has_value() &&
         (!std::isfinite(*notifiedDisplayScale) || *notifiedDisplayScale <= 0.0F ||
          *notifiedDisplayScale > 8.0F))) {
        return Result<bool>::Err(
            ErrorCode::InvalidData,
            "Editor UI scale rebuild policy requires current display and user scales in "
            "(0,8]",
            duct::ErrorSubsystem::Editor);
    }
    const bool displayScaleChanged = notifiedDisplayScale.has_value() &&
                                     std::abs(*notifiedDisplayScale - currentDisplayScale) > 0.01F;
    return Result<bool>::Ok(displayScaleChanged ||
                            std::abs(requestedUserScale - currentUserScale) > 0.01F);
}

auto BuildFormalEditorProductUiHostDesc(std::string shaderDir, std::uint32_t framesInFlight)
    -> EditorProductUiHostDesc {
    EditorProductUiHostDesc desc{
        .shaderDir = std::move(shaderDir),
        .framesInFlight = framesInFlight,
        .ownerName = "EditorRenderPath",
    };
    desc.backendOptions.multiViewportPolicy = imgui_backend::MultiViewportPolicy::Required;
    desc.backendOptions.supplementalPresentMode = rhi::PresentMode::Fifo;
    return desc;
}

EditorProductUiHost::~EditorProductUiHost() {
    if (generationLive_ || state_ == EditorUiHostState::FrameActive ||
        finalizedFrame_.has_value()) {
        std::terminate();
    }
}

auto EditorProductUiHost::Initialize(app::EngineContext& engine,
                                     const EditorProductUiHostDesc& desc) -> Result<void> {
    if (state_ != EditorUiHostState::Cold) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorProductUiHost::Initialize requires Cold state, got " +
                                     std::string(StateName(state_)),
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc.shaderDir.empty() || desc.ownerName.empty() || desc.framesInFlight == 0 ||
        !std::isfinite(desc.initialUserScale) || desc.initialUserScale <= 0.0F ||
        desc.initialUserScale > 8.0F) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorProductUiHost::Initialize requires shaderDir, ownerName, framesInFlight, and "
            "an initial user scale in (0,8]",
            duct::ErrorSubsystem::Editor);
    }

    desc_ = desc;
    auto initialized = InitializeGeneration(engine);
    if (initialized.IsErr()) {
        RollbackPartialGeneration();
        desc_ = EditorProductUiHostDesc{};
        requestedScaleEnvironment_.reset();
        requestedDisplayScale_.reset();
        primaryWindow_.reset();
        state_ = EditorUiHostState::Cold;
        return initialized;
    }
    primaryWindow_ = engine.window->Id();
    state_ = EditorUiHostState::Ready;
    return Result<void>::Ok();
}

auto EditorProductUiHost::ProcessEvent(const platform::Event& event)
    -> Result<EditorProductUiEventResult> {
    if (state_ == EditorUiHostState::Cold || state_ == EditorUiHostState::Destroyed) {
        return Result<EditorProductUiEventResult>::Ok(EditorProductUiEventResult{});
    }
    if (state_ == EditorUiHostState::RebuildPending) {
        return Result<EditorProductUiEventResult>::Ok(EditorProductUiEventResult{
            .initialized = true,
            .interactionFrozen = true,
        });
    }
    if (state_ == EditorUiHostState::Failed) {
        return Result<EditorProductUiEventResult>::Err(
            ErrorCode::InvalidState, "EditorProductUiHost::ProcessEvent rejected in Failed state",
            duct::ErrorSubsystem::Editor);
    }

    auto backend = RequireBackend("ProcessEvent");
    if (backend.IsErr()) {
        return Result<EditorProductUiEventResult>::Err(std::move(backend).TakeError());
    }
    if (event.type == platform::EventType::Quit ||
        (primaryWindow_.has_value() && event.windowId == *primaryWindow_)) {
        resizeController_.HandleEvent(event);
    }
    auto processed = backend.Unwrap()->ProcessEvent(event);
    if (processed.IsErr()) {
        return Result<EditorProductUiEventResult>::Err(std::move(processed).TakeError());
    }
    auto capture = backend.Unwrap()->InputCaptureState();
    if (capture.IsErr()) {
        return Result<EditorProductUiEventResult>::Err(std::move(capture).TakeError());
    }
    return Result<EditorProductUiEventResult>::Ok(EditorProductUiEventResult{
        .initialized = true,
        .interactionFrozen = resizeController_.FreezesInteraction(),
        .capture = capture.Unwrap(),
    });
}

auto EditorProductUiHost::BeginFrame(platform::Window& window, float deltaSeconds)
    -> Result<EditorUiFrameSession> {
    if (state_ != EditorUiHostState::Ready) {
        return Result<EditorUiFrameSession>::Err(
            ErrorCode::InvalidState,
            "EditorProductUiHost::BeginFrame requires Ready state, got " +
                std::string(StateName(state_)),
            duct::ErrorSubsystem::Editor);
    }
    if (finalizedFrame_.has_value()) {
        return Result<EditorUiFrameSession>::Err(
            ErrorCode::InvalidState,
            "EditorProductUiHost::BeginFrame requires the finalized frame to be consumed",
            duct::ErrorSubsystem::Editor);
    }
    auto backend = RequireBackend("BeginFrame");
    if (backend.IsErr()) {
        return Result<EditorUiFrameSession>::Err(std::move(backend).TakeError());
    }
    auto session = EditorUiFrameSession::Begin(*this, *backend.Unwrap(), window, dguiRuntime_,
                                               uiRuntime_, deltaSeconds);
    if (session.IsErr()) {
        TransitionToFailed();
        return Result<EditorUiFrameSession>::Err(std::move(session).TakeError());
    }
    state_ = EditorUiHostState::FrameActive;
    return session;
}

auto EditorProductUiHost::FinalizeFrame(EditorUiFrameSession&& session) -> Result<void> {
    if (state_ != EditorUiHostState::FrameActive) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorProductUiHost::FinalizeFrame requires FrameActive state",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!session.IsActive()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorProductUiHost::FinalizeFrame requires an active session",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!session.BelongsTo(*this)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorProductUiHost::FinalizeFrame received a foreign session",
                                 duct::ErrorSubsystem::Editor);
    }
    auto dguiFrame = session.ActiveDguiFrame();
    if (dguiFrame.IsErr()) {
        Error failure = std::move(dguiFrame).TakeError();
        auto aborted = session.Abort();
        if (aborted.IsErr()) {
            failure = std::move(failure).WithRelated(std::move(aborted).TakeError());
            TransitionToFailed();
        } else {
            state_ = EditorUiHostState::Ready;
        }
        return Result<void>::Err(std::move(failure));
    }
    auto resizePresentation = resizeController_.DrawPresentation(dguiFrame.Unwrap().get());
    if (resizePresentation.IsErr()) {
        Error failure = std::move(resizePresentation).TakeError();
        auto aborted = session.Abort();
        if (aborted.IsErr()) {
            failure = std::move(failure).WithRelated(std::move(aborted).TakeError());
            TransitionToFailed();
        } else {
            state_ = EditorUiHostState::Ready;
        }
        return Result<void>::Err(std::move(failure));
    }
    auto finalized = session.End();
    if (finalized.IsErr()) {
        // EditorUiFrameSession::End either aborts the semantic/backend frame or clears the
        // backend's active token before returning an error. The generation remains reusable; the
        // caller decides whether its own product transaction was also restored successfully.
        state_ = EditorUiHostState::Ready;
        return Result<void>::Err(std::move(finalized).TakeError());
    }
    state_ = EditorUiHostState::Ready;
    finalizedFrame_ = finalized.Unwrap();
    return Result<void>::Ok();
}

auto EditorProductUiHost::AbortFrame(EditorUiFrameSession&& session) -> Result<void> {
    if (state_ != EditorUiHostState::FrameActive) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorProductUiHost::AbortFrame requires FrameActive state",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!session.IsActive()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorProductUiHost::AbortFrame requires an active session",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!session.BelongsTo(*this)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorProductUiHost::AbortFrame received a foreign session",
                                 duct::ErrorSubsystem::Editor);
    }
    auto aborted = session.Abort();
    if (aborted.IsErr()) {
        TransitionToFailed();
        return aborted;
    }
    state_ = EditorUiHostState::Ready;
    return Result<void>::Ok();
}

auto EditorProductUiHost::HasFinalizedFrame() const noexcept -> bool {
    return finalizedFrame_.has_value();
}

auto EditorProductUiHost::DiscardFinalizedFrame() -> Result<void> {
    if (state_ != EditorUiHostState::Ready) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorProductUiHost::DiscardFinalizedFrame requires Ready state",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!finalizedFrame_.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "EditorProductUiHost::DiscardFinalizedFrame requires a finalized frame",
            duct::ErrorSubsystem::Editor);
    }
    auto backend = RequireBackend("DiscardFinalizedFrame");
    if (backend.IsErr()) {
        return Result<void>::Err(std::move(backend).TakeError());
    }
    const auto token = *finalizedFrame_;
    auto discarded = backend.Unwrap()->DiscardFinalizedFrame(token);
    finalizedFrame_.reset();
    if (discarded.IsErr()) {
        TransitionToFailed();
        return discarded;
    }
    return Result<void>::Ok();
}

auto EditorProductUiHost::RenderFinalizedFrame(rhi::RHICommandList& commandList,
                                               std::uint32_t frameSlot,
                                               render::RenderFrameSerial renderSerial)
    -> Result<void> {
    if (state_ != EditorUiHostState::Ready) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorProductUiHost::RenderFinalizedFrame requires Ready state",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!finalizedFrame_.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "EditorProductUiHost::RenderFinalizedFrame requires a finalized frame",
            duct::ErrorSubsystem::Editor);
    }
    if (renderSerial.value == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorProductUiHost::RenderFinalizedFrame requires render serial",
                                 duct::ErrorSubsystem::Editor);
    }
    auto backend = RequireBackend("RenderFinalizedFrame");
    if (backend.IsErr()) {
        return Result<void>::Err(std::move(backend).TakeError());
    }
    const auto token = *finalizedFrame_;
    auto rendered = backend.Unwrap()->Render(commandList, frameSlot, token, renderSerial.value);
    finalizedFrame_.reset();
    if (rendered.IsErr()) {
        TransitionToFailed();
        return rendered;
    }
    return Result<void>::Ok();
}

auto EditorProductUiHost::BuildMultiViewportFrameGraph(
    frame_graph::FrameGraph& frameGraph,
    std::span<const rhi::AcquiredPresentationTarget> acquiredTargets,
    rhi::FrameResourceContext frameResource, render::RenderFrameSerial renderSerial,
    rhi::ClearColor clearColor, std::span<const frame_graph::ResourceHandle> sampledResources)
    -> Result<void> {
    if (state_ != EditorUiHostState::Ready || !finalizedFrame_.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "EditorProductUiHost::BuildMultiViewportFrameGraph requires Ready state and a "
            "finalized frame",
            ErrorSubsystem::Editor);
    }
    if (renderSerial.value == 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorProductUiHost::BuildMultiViewportFrameGraph requires render serial",
            ErrorSubsystem::Editor);
    }
    auto backend = RequireBackend("BuildMultiViewportFrameGraph");
    if (backend.IsErr()) {
        return Result<void>::Err(std::move(backend).TakeError());
    }
    const auto token = *finalizedFrame_;
    auto built = backend.Unwrap()->BuildMultiViewportFrameGraph(
        frameGraph, acquiredTargets, frameResource, renderSerial.value, token, clearColor,
        sampledResources);
    finalizedFrame_.reset();
    if (built.IsErr()) {
        TransitionToFailed();
        return built;
    }
    return Result<void>::Ok();
}

auto EditorProductUiHost::IsMultiViewportRequired() const noexcept -> bool {
    return generationLive_ && backend_ != nullptr && backend_->IsMultiViewportRequired();
}

auto EditorProductUiHost::OwnsSupplementalWindow(platform::WindowId window) const noexcept -> bool {
    return generationLive_ && backend_ != nullptr && backend_->OwnsSupplementalWindow(window);
}

auto EditorProductUiHost::CollectSupplementalPresentationTargets() const
    -> Result<std::vector<rhi::PresentationTargetHandle>> {
    auto backend = RequireBackend("CollectSupplementalPresentationTargets");
    if (backend.IsErr()) {
        return Result<std::vector<rhi::PresentationTargetHandle>>::Err(
            std::move(backend).TakeError());
    }
    return backend.Unwrap()->CollectSupplementalPresentationTargets();
}

auto EditorProductUiHost::ProcessSupplementalPresentationFrameReport(
    const imgui_backend::SupplementalPresentationFrameReportView& report) -> Result<void> {
    auto backend = RequireBackend("ProcessSupplementalPresentationFrameReport");
    if (backend.IsErr()) {
        return Result<void>::Err(std::move(backend).TakeError());
    }
    return backend.Unwrap()->ProcessSupplementalPresentationFrameReport(report);
}

auto EditorProductUiHost::TakeSupplementalPresentationFaults()
    -> Result<std::vector<imgui_backend::SupplementalPresentationFault>> {
    auto backend = RequireBackend("TakeSupplementalPresentationFaults");
    if (backend.IsErr()) {
        return Result<std::vector<imgui_backend::SupplementalPresentationFault>>::Err(
            std::move(backend).TakeError());
    }
    return backend.Unwrap()->TakeSupplementalPresentationFaults();
}

auto EditorProductUiHost::GetSupplementalPresentationDiagnostics() const
    -> Result<imgui_backend::SupplementalPresentationDiagnostics> {
    auto backend = RequireBackend("GetSupplementalPresentationDiagnostics");
    if (backend.IsErr()) {
        return Result<imgui_backend::SupplementalPresentationDiagnostics>::Err(
            std::move(backend).TakeError());
    }
    return backend.Unwrap()->GetSupplementalPresentationDiagnostics();
}

auto EditorProductUiHost::ServiceSupplementalPresentationRetirements(
    rhi::PresentationRetirementServiceMode mode) -> Result<void> {
    auto backend = RequireBackend("ServiceSupplementalPresentationRetirements");
    if (backend.IsErr()) {
        return Result<void>::Err(std::move(backend).TakeError());
    }
    return backend.Unwrap()->ServiceSupplementalPresentationRetirements(mode);
}

auto EditorProductUiHost::QueryPlatformViewport(dgui::DguiPlatformViewportId viewport) const
    -> Result<dgui::DguiPlatformViewportInfo> {
    if (!viewport.IsValid()) {
        return Result<dgui::DguiPlatformViewportInfo>::Err(
            ErrorCode::InvalidData,
            "EditorProductUiHost::QueryPlatformViewport requires a valid DGUI viewport",
            ErrorSubsystem::Editor);
    }
    auto backend = RequireBackend("QueryPlatformViewport");
    if (backend.IsErr()) {
        return Result<dgui::DguiPlatformViewportInfo>::Err(std::move(backend).TakeError());
    }
    auto info = backend.Unwrap()->QueryPlatformViewport(
        imgui_backend::ImGuiPlatformViewportId{viewport.Value()});
    if (info.IsErr()) {
        return Result<dgui::DguiPlatformViewportInfo>::Err(std::move(info).TakeError());
    }
    const auto& backendInfo = info.Unwrap();
    dgui::DguiPlatformViewportInfo mapped{
        .id = viewport,
        .windowId = backendInfo.windowId,
        .kind = backendInfo.kind == imgui_backend::ImGuiPlatformViewportKind::Primary
                    ? dgui::DguiPlatformViewportKind::Primary
                    : dgui::DguiPlatformViewportKind::Auxiliary,
        .logicalWidth = backendInfo.logicalWidth,
        .logicalHeight = backendInfo.logicalHeight,
        .dpiScale = backendInfo.dpiScale,
        .active = backendInfo.active,
        .focused = backendInfo.focused,
        .maximized = backendInfo.maximized,
    };
    auto valid = dgui::ValidateDguiPlatformViewportInfo(mapped);
    if (valid.IsErr()) {
        return Result<dgui::DguiPlatformViewportInfo>::Err(std::move(valid).TakeError());
    }
    return Result<dgui::DguiPlatformViewportInfo>::Ok(mapped);
}

auto EditorProductUiHost::ConfigureToolWindow(
    dgui::DguiPlatformViewportId viewport, const platform::WindowSizeConstraints& sizeConstraints)
    -> Result<platform::WindowChromeCapabilities> {
    if (!viewport.IsValid()) {
        return Result<platform::WindowChromeCapabilities>::Err(
            ErrorCode::InvalidData,
            "EditorProductUiHost::ConfigureToolWindow requires a valid DGUI viewport",
            ErrorSubsystem::Editor);
    }
    auto backend = RequireBackend("ConfigureToolWindow");
    if (backend.IsErr()) {
        return Result<platform::WindowChromeCapabilities>::Err(std::move(backend).TakeError());
    }
    return backend.Unwrap()->ConfigureToolWindow(
        imgui_backend::ImGuiPlatformViewportId{viewport.Value()}, sizeConstraints);
}

auto EditorProductUiHost::SubmitHitTestProvider(dgui::DguiPlatformViewportId viewport,
                                                platform::WindowHitTestProvider provider)
    -> Result<void> {
    if (!viewport.IsValid()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorProductUiHost::SubmitHitTestProvider requires a valid DGUI viewport",
            ErrorSubsystem::Editor);
    }
    auto backend = RequireBackend("SubmitHitTestProvider");
    if (backend.IsErr()) {
        return Result<void>::Err(std::move(backend).TakeError());
    }
    return backend.Unwrap()->SubmitPlatformViewportHitTest(
        imgui_backend::ImGuiPlatformViewportId{viewport.Value()}, std::move(provider));
}

auto EditorProductUiHost::Minimize(dgui::DguiPlatformViewportId viewport) -> Result<void> {
    if (!viewport.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorProductUiHost::Minimize requires a valid DGUI viewport",
                                 ErrorSubsystem::Editor);
    }
    auto backend = RequireBackend("Minimize");
    if (backend.IsErr()) {
        return Result<void>::Err(std::move(backend).TakeError());
    }
    return backend.Unwrap()->MinimizePlatformViewport(
        imgui_backend::ImGuiPlatformViewportId{viewport.Value()});
}

auto EditorProductUiHost::MaximizeOrRestore(dgui::DguiPlatformViewportId viewport) -> Result<void> {
    if (!viewport.IsValid()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorProductUiHost::MaximizeOrRestore requires a valid DGUI viewport",
            ErrorSubsystem::Editor);
    }
    auto backend = RequireBackend("MaximizeOrRestore");
    if (backend.IsErr()) {
        return Result<void>::Err(std::move(backend).TakeError());
    }
    return backend.Unwrap()->MaximizeOrRestorePlatformViewport(
        imgui_backend::ImGuiPlatformViewportId{viewport.Value()});
}

auto EditorProductUiHost::HandleFramebufferResized(std::uint32_t width, std::uint32_t height)
    -> Result<void> {
    if (state_ == EditorUiHostState::Cold || state_ == EditorUiHostState::RebuildPending ||
        state_ == EditorUiHostState::Destroyed) {
        return Result<void>::Ok();
    }
    if (state_ == EditorUiHostState::Failed) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "EditorProductUiHost::HandleFramebufferResized rejected in Failed state",
            duct::ErrorSubsystem::Editor);
    }
    if (width == 0 || height == 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorProductUiHost::HandleFramebufferResized requires a valid extent",
            duct::ErrorSubsystem::Editor);
    }
    return resizeController_.OnFramebufferResized(width, height);
}

void EditorProductUiHost::NotifyPresentSucceeded(std::uint32_t width,
                                                 std::uint32_t height) noexcept {
    resizeController_.NotifyPresentSucceeded(width, height);
}

auto EditorProductUiHost::RegisterTexture(rhi::TextureHandle texture, rhi::SamplerHandle sampler)
    -> Result<ui_runtime::UiTextureHandle> {
    auto backend = RequireBackend("RegisterTexture");
    if (backend.IsErr()) {
        return Result<ui_runtime::UiTextureHandle>::Err(std::move(backend).TakeError());
    }
    return backend.Unwrap()->RegisterTexture(texture, sampler);
}

auto EditorProductUiHost::UpdateTextureForCurrentFrame(ui_runtime::UiTextureHandle handle,
                                                       rhi::TextureHandle texture,
                                                       rhi::SamplerHandle sampler,
                                                       std::uint32_t frameSlot) -> Result<void> {
    auto backend = RequireBackend("UpdateTextureForCurrentFrame");
    if (backend.IsErr()) {
        return Result<void>::Err(std::move(backend).TakeError());
    }
    return backend.Unwrap()->UpdateTexture(handle, texture, sampler, frameSlot);
}

auto EditorProductUiHost::RequestUnregisterTexture(ui_runtime::UiTextureHandle handle)
    -> Result<void> {
    if (state_ != EditorUiHostState::Ready || finalizedFrame_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorProductUiHost::RequestUnregisterTexture requires Ready "
                                 "state without finalized frame",
                                 duct::ErrorSubsystem::Editor);
    }
    auto backend = RequireBackend("RequestUnregisterTexture");
    if (backend.IsErr()) {
        return Result<void>::Err(std::move(backend).TakeError());
    }
    return backend.Unwrap()->RequestUnregisterTexture(handle);
}

auto EditorProductUiHost::InputCaptureState() const -> Result<imgui_backend::UiInputCaptureState> {
    auto backend = RequireBackend("InputCaptureState");
    if (backend.IsErr()) {
        return Result<imgui_backend::UiInputCaptureState>::Err(std::move(backend).TakeError());
    }
    return backend.Unwrap()->InputCaptureState();
}

auto EditorProductUiHost::ResolveScaleEnvironment(platform::Window& window, float userScale) const
    -> Result<ui_runtime::UiScaleEnvironment> {
    auto pixelDensity = window.GetPixelDensity();
    if (pixelDensity.IsErr()) {
        return duct::PropagateError(std::move(pixelDensity).TakeError(),
                                    "EditorProductUiHost pixel density");
    }
    return ui_runtime::MakeUiScaleEnvironment(pixelDensity.Unwrap(), userScale);
}

auto EditorProductUiHost::WouldScaleChange(float userScale,
                                           std::optional<float> notifiedDisplayScale) const
    -> Result<bool> {
    if (!generationLive_) {
        return Result<bool>::Err(ErrorCode::NotInitialized,
                                 "EditorProductUiHost has no live scale generation",
                                 duct::ErrorSubsystem::Editor);
    }
    return detail::ShouldRequestEditorUiScaleRebuild(displayScale_, scaleEnvironment_.userScale,
                                                     userScale, notifiedDisplayScale);
}

auto EditorProductUiHost::RequestScaleRebuild(platform::Window& window, float userScale,
                                              std::optional<float> notifiedDisplayScale)
    -> Result<void> {
    if (state_ != EditorUiHostState::Ready || finalizedFrame_.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "EditorProductUiHost::RequestScaleRebuild requires Ready state without finalized frame",
            duct::ErrorSubsystem::Editor);
    }
    auto requested = ResolveScaleEnvironment(window, userScale);
    if (requested.IsErr()) {
        return Result<void>::Err(std::move(requested).TakeError());
    }
    auto policy = detail::ShouldRequestEditorUiScaleRebuild(
        displayScale_, scaleEnvironment_.userScale, userScale, notifiedDisplayScale);
    if (policy.IsErr()) {
        return Result<void>::Err(std::move(policy).TakeError());
    }
    if (!policy.Unwrap()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "EditorProductUiHost::RequestScaleRebuild requires a changed display or user scale",
            duct::ErrorSubsystem::Editor);
    }
    requestedScaleEnvironment_ = requested.Unwrap();
    requestedDisplayScale_ = notifiedDisplayScale.value_or(displayScale_);
    state_ = EditorUiHostState::RebuildPending;
    return Result<void>::Ok();
}

auto EditorProductUiHost::RebuildAfterDrain(app::EngineContext& engine) -> Result<void> {
    if (state_ != EditorUiHostState::RebuildPending || finalizedFrame_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorProductUiHost::RebuildAfterDrain requires RebuildPending "
                                 "without finalized frame",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!requestedScaleEnvironment_.has_value() || !requestedDisplayScale_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorProductUiHost rebuild has no requested scale environment",
                                 duct::ErrorSubsystem::Editor);
    }
    if (engine.rhiDevice == nullptr || engine.window == nullptr) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "EditorProductUiHost rebuild requires RHI device and window",
                                 duct::ErrorSubsystem::Editor);
    }
    auto destroyed = DestroyGenerationAfterDrain();
    if (destroyed.IsErr()) {
        return destroyed;
    }
    auto initialized = InitializeGeneration(engine);
    if (initialized.IsErr()) {
        RollbackPartialGeneration();
        requestedScaleEnvironment_.reset();
        requestedDisplayScale_.reset();
        TransitionToFailed();
        return initialized;
    }
    requestedScaleEnvironment_.reset();
    requestedDisplayScale_.reset();
    state_ = EditorUiHostState::Ready;
    return Result<void>::Ok();
}

auto EditorProductUiHost::ShutdownAfterDrain(app::EngineContext& engine) -> Result<void> {
    (void)engine;
    if (state_ == EditorUiHostState::Destroyed) {
        return Result<void>::Ok();
    }
    if (state_ == EditorUiHostState::FrameActive || finalizedFrame_.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "EditorProductUiHost::ShutdownAfterDrain requires no active or finalized UI frame",
            duct::ErrorSubsystem::Editor);
    }
    if (generationLive_) {
        auto destroyed = DestroyGenerationAfterDrain();
        if (destroyed.IsErr()) {
            return destroyed;
        }
    }
    displayScale_ = 0.0F;
    requestedDisplayScale_.reset();
    primaryWindow_.reset();
    state_ = EditorUiHostState::Destroyed;
    return Result<void>::Ok();
}

auto EditorProductUiHost::IsInitialized() const noexcept -> bool {
    return IsUsableState(state_);
}

auto EditorProductUiHost::State() const noexcept -> EditorUiHostState {
    return state_;
}

auto EditorProductUiHost::ScaleEnvironment() const noexcept
    -> const ui_runtime::UiScaleEnvironment& {
    return scaleEnvironment_;
}

auto EditorProductUiHost::HasLiveGeneration() const noexcept -> bool {
    return generationLive_;
}

auto EditorProductUiHost::UiRuntime() noexcept -> ui_runtime::EditorUiRuntime& {
    return uiRuntime_;
}

auto EditorProductUiHost::DguiRuntime() noexcept -> dgui::DguiRuntime& {
    return dguiRuntime_;
}

auto EditorProductUiHost::InitializeGeneration(app::EngineContext& engine) -> Result<void> {
    if (engine.rhiDevice == nullptr || engine.window == nullptr) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "EditorProductUiHost requires RHI device and window",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!backend_) {
        backend_ = std::make_unique<imgui_backend::ImGuiBackend>();
    }

    ui_runtime::UiScaleEnvironment requestedScale;
    if (requestedScaleEnvironment_.has_value()) {
        requestedScale = *requestedScaleEnvironment_;
    } else {
        auto initialScale = ResolveScaleEnvironment(*engine.window, desc_.initialUserScale);
        if (initialScale.IsErr()) {
            return Result<void>::Err(std::move(initialScale).TakeError());
        }
        requestedScale = initialScale.Unwrap();
    }

    float generationDisplayScale = 0.0F;
    if (requestedDisplayScale_.has_value()) {
        generationDisplayScale = *requestedDisplayScale_;
    } else {
        auto displayScale = engine.window->GetDisplayScale();
        if (displayScale.IsErr()) {
            return duct::PropagateError(std::move(displayScale).TakeError(),
                                        "EditorProductUiHost display scale");
        }
        generationDisplayScale = displayScale.Unwrap();
    }
    if (!std::isfinite(generationDisplayScale) || generationDisplayScale <= 0.0F ||
        generationDisplayScale > 8.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorProductUiHost display scale must be in (0,8]",
                                 duct::ErrorSubsystem::Editor);
    }

    auto backendInfo =
        InitializeEditorProductUiBackend(*backend_, engine, desc_.framesInFlight, desc_.shaderDir,
                                         desc_.ownerName, desc_.backendOptions, requestedScale);
    if (backendInfo.IsErr()) {
        return Result<void>::Err(std::move(backendInfo).TakeError());
    }
    const auto& info = backendInfo.Unwrap();
    ui_runtime::EditorUiRuntimeDesc runtimeDesc{
        .themeId = desc_.themeId,
        .fontResolver = &backend_->GetFontResolver(),
        .iconAtlases = info.iconAtlases,
        .iconManifest = ui_runtime::GeneratedEditorIconManifest(),
        .texturePolicy = info.texturePolicy,
        .scale = info.scale,
    };
    auto runtime = uiRuntime_.Initialize(runtimeDesc);
    if (runtime.IsErr()) {
        backend_->Shutdown();
        return duct::PropagateError(std::move(runtime).TakeError(),
                                    "EditorProductUiHost UI runtime");
    }

    auto resize = resizeController_.Initialize(*engine.window);
    if (resize.IsErr()) {
        uiRuntime_.Reset();
        backend_->Shutdown();
        return duct::PropagateError(std::move(resize).TakeError(), "EditorProductUiHost resize");
    }
    scaleEnvironment_ = info.scale;
    displayScale_ = generationDisplayScale;
    generationLive_ = true;
    return Result<void>::Ok();
}

auto EditorProductUiHost::DestroyGenerationAfterDrain() -> Result<void> {
    if (!generationLive_) {
        return Result<void>::Ok();
    }
    resizeController_.Shutdown();
    if (backend_) {
        backend_->Shutdown();
    }
    dguiRuntime_.Reset();
    uiRuntime_.Reset();
    finalizedFrame_.reset();
    scaleEnvironment_ = {};
    generationLive_ = false;
    return Result<void>::Ok();
}

void EditorProductUiHost::RollbackPartialGeneration() noexcept {
    resizeController_.Shutdown();
    if (backend_) {
        backend_->Shutdown();
    }
    dguiRuntime_.Reset();
    uiRuntime_.Reset();
    finalizedFrame_.reset();
    scaleEnvironment_ = {};
    displayScale_ = 0.0F;
    requestedDisplayScale_.reset();
    generationLive_ = false;
}

void EditorProductUiHost::OnFrameSlotRetired(render::RenderFrameSlot,
                                             render::RenderFrameSerial serial) {
    if (backend_ == nullptr || serial.value == 0) {
        std::terminate();
    }
    backend_->NotifyRenderFrameRetired(serial.value);
}

void EditorProductUiHost::OnFrameSlotCanceled(render::RenderFrameSlot,
                                              render::RenderFrameSerial serial) {
    if (backend_ == nullptr || serial.value == 0) {
        std::terminate();
    }
    backend_->NotifyRenderFrameCanceled(serial.value);
}

auto EditorProductUiHost::RequireBackend(std::string_view operation) const
    -> Result<imgui_backend::ImGuiBackend*> {
    if (state_ == EditorUiHostState::Cold) {
        return Result<imgui_backend::ImGuiBackend*>::Err(
            ErrorCode::NotInitialized,
            "EditorProductUiHost::" + std::string(operation) + " requires an initialized host",
            duct::ErrorSubsystem::Editor);
    }
    if (!IsUsableState(state_)) {
        return Result<imgui_backend::ImGuiBackend*>::Err(
            ErrorCode::InvalidState,
            "EditorProductUiHost::" + std::string(operation) + " rejected in " +
                std::string(StateName(state_)) + " state",
            duct::ErrorSubsystem::Editor);
    }
    if (!generationLive_ || backend_ == nullptr) {
        return Result<imgui_backend::ImGuiBackend*>::Err(
            ErrorCode::NotInitialized,
            "EditorProductUiHost::" + std::string(operation) + " requires a live backend",
            duct::ErrorSubsystem::Editor);
    }
    return Result<imgui_backend::ImGuiBackend*>::Ok(backend_.get());
}

void EditorProductUiHost::TransitionToFailed() noexcept {
    state_ = EditorUiHostState::Failed;
}

} // namespace duct::editor
