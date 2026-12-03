#include "editor_product_ui_host.h"

#include "editor_product_ui_backend.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"

#include <cmath>
#include <exception>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto IsUsableState(UiHostState state) noexcept -> bool {
    return state == UiHostState::Ready || state == UiHostState::FrameActive;
}

[[nodiscard]] auto StateName(UiHostState state) noexcept -> const char* {
    switch (state) {
    case UiHostState::Cold:
        return "Cold";
    case UiHostState::Ready:
        return "Ready";
    case UiHostState::FrameActive:
        return "FrameActive";
    case UiHostState::RebuildPending:
        return "RebuildPending";
    case UiHostState::Failed:
        return "Failed";
    case UiHostState::Destroyed:
        return "Destroyed";
    }
    return "Unknown";
}

} // namespace

auto detail::ShouldRequestUiScaleRebuild(float currentDisplayScale, float currentUserScale,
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

auto BuildProductUiHostDesc(std::string shaderDir, std::uint32_t framesInFlight)
    -> ProductUiHostDesc {
    ProductUiHostDesc desc{
        .shaderDir = std::move(shaderDir),
        .framesInFlight = framesInFlight,
        .ownerName = "EditorRenderPath",
    };
    desc.backendOptions.multiViewportPolicy = imgui_backend::MultiViewportPolicy::Required;
    desc.backendOptions.supplementalPresentMode = rhi::PresentMode::Fifo;
    return desc;
}

ProductUiHost::~ProductUiHost() {
    if (generationLive_ || state_ == UiHostState::FrameActive || finalizedFrame_.has_value()) {
        std::terminate();
    }
}

auto ProductUiHost::Initialize(app::EngineContext& engine, const ProductUiHostDesc& desc)
    -> Result<void> {
    if (state_ != UiHostState::Cold) {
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
        desc_ = ProductUiHostDesc{};
        requestedScaleEnvironment_.reset();
        requestedDisplayScale_.reset();
        primaryWindow_.reset();
        state_ = UiHostState::Cold;
        return initialized;
    }
    primaryWindow_ = engine.window->Id();
    state_ = UiHostState::Ready;
    return Result<void>::Ok();
}

auto ProductUiHost::ProcessEvent(const platform::Event& event, bool deliverInput)
    -> Result<ProductUiEventResult> {
    if (state_ == UiHostState::Cold || state_ == UiHostState::Destroyed) {
        return Result<ProductUiEventResult>::Ok(ProductUiEventResult{});
    }
    if (state_ == UiHostState::RebuildPending) {
        return Result<ProductUiEventResult>::Ok(ProductUiEventResult{
            .initialized = true,
            .interactionFrozen = true,
        });
    }
    if (state_ == UiHostState::Failed) {
        return Result<ProductUiEventResult>::Err(
            ErrorCode::InvalidState, "EditorProductUiHost::ProcessEvent rejected in Failed state",
            duct::ErrorSubsystem::Editor);
    }

    auto backend = RequireBackend("ProcessEvent");
    if (backend.IsErr()) {
        return Result<ProductUiEventResult>::Err(std::move(backend).TakeError());
    }
    const bool wasFrozen = InteractionFrozen();
    if (event.type == platform::EventType::Quit ||
        (primaryWindow_.has_value() && event.windowId == *primaryWindow_)) {
        resizeController_.HandleEvent(event);
    }
    if (!wasFrozen && InteractionFrozen()) {
        DUCT_TRY(backend.Unwrap()->CancelInput());
    }
    const bool input = event.type == platform::EventType::KeyDown ||
                       event.type == platform::EventType::KeyUp ||
                       event.type == platform::EventType::TextInput ||
                       event.type == platform::EventType::MouseMove ||
                       event.type == platform::EventType::MouseButtonDown ||
                       event.type == platform::EventType::MouseButtonUp ||
                       event.type == platform::EventType::MouseWheel;
    auto processed = input && (!deliverInput || InteractionFrozen())
                         ? Result<void>::Ok()
                         : backend.Unwrap()->ProcessEvent(event);
    if (processed.IsErr()) {
        return Result<ProductUiEventResult>::Err(std::move(processed).TakeError());
    }
    return backend.Unwrap()->InputCaptureState().Map([&](auto capture) {
        return ProductUiEventResult{
            .initialized = true,
            .interactionFrozen = resizeController_.FreezesInteraction(),
            .capture = capture,
        };
    });
}

auto ProductUiHost::InteractionFrozen() const noexcept -> bool {
    return state_ == UiHostState::RebuildPending || resizeController_.FreezesInteraction();
}

auto ProductUiHost::ProcessedInputEvents() const noexcept
    -> std::span<const imgui_backend::InputEvent> {
    return backend_ ? backend_->ProcessedInputEvents()
                    : std::span<const imgui_backend::InputEvent>{};
}

auto ProductUiHost::BeginFrame(platform::Window& window, float deltaSeconds,
                               const imgui_backend::InputEventHandler& inputHandler)
    -> Result<UiFrameSession> {
    if (state_ != UiHostState::Ready) {
        return Result<UiFrameSession>::Err(
            ErrorCode::InvalidState,
            "EditorProductUiHost::BeginFrame requires Ready state, got " +
                std::string(StateName(state_)),
            duct::ErrorSubsystem::Editor);
    }
    if (finalizedFrame_.has_value()) {
        return Result<UiFrameSession>::Err(
            ErrorCode::InvalidState,
            "EditorProductUiHost::BeginFrame requires the finalized frame to be consumed",
            duct::ErrorSubsystem::Editor);
    }
    auto backend = RequireBackend("BeginFrame");
    if (backend.IsErr()) {
        return Result<UiFrameSession>::Err(std::move(backend).TakeError());
    }
    auto session = UiFrameSession::Begin(*this, *backend.Unwrap(), window, dguiRuntime_, uiRuntime_,
                                         deltaSeconds, inputHandler);
    if (session.IsErr()) {
        TransitionToFailed();
        return Result<UiFrameSession>::Err(std::move(session).TakeError());
    }
    state_ = UiHostState::FrameActive;
    return session;
}

auto ProductUiHost::FinalizeFrame(UiFrameSession&& session, bool suppressNativeTextInput)
    -> Result<void> {
    if (state_ != UiHostState::FrameActive) {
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
            state_ = UiHostState::Ready;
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
            state_ = UiHostState::Ready;
        }
        return Result<void>::Err(std::move(failure));
    }
    auto finalized = session.End(suppressNativeTextInput);
    if (finalized.IsErr()) {
        // UiFrameSession::End either aborts the semantic/backend frame or clears the
        // backend's active token before returning an error. The generation remains reusable; the
        // caller decides whether its own product transaction was also restored successfully.
        state_ = UiHostState::Ready;
        return Result<void>::Err(std::move(finalized).TakeError());
    }
    state_ = UiHostState::Ready;
    finalizedFrame_ = finalized.Unwrap();
    return Result<void>::Ok();
}

auto ProductUiHost::AbortFrame(UiFrameSession&& session) -> Result<void> {
    if (state_ != UiHostState::FrameActive) {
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
    state_ = UiHostState::Ready;
    return Result<void>::Ok();
}

auto ProductUiHost::HasFinalizedFrame() const noexcept -> bool {
    return finalizedFrame_.has_value();
}

auto ProductUiHost::DiscardFinalizedFrame() -> Result<void> {
    if (state_ != UiHostState::Ready) {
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

auto ProductUiHost::DiscardFramesForLostClose() -> Result<void> {
    if (state_ == UiHostState::Cold || state_ == UiHostState::Destroyed) {
        return Result<void>::Ok();
    }
    std::optional<Error> failure;
    if (finalizedFrame_.has_value()) {
        auto discarded = DiscardFinalizedFrame();
        if (discarded.IsErr()) {
            failure = std::move(discarded).TakeError();
        }
    }
    if (state_ == UiHostState::FrameActive) {
        auto aborted = AbortActiveFrame();
        if (aborted.IsErr()) {
            if (failure.has_value()) {
                failure = std::move(*failure).WithRelated(std::move(aborted).TakeError());
            } else {
                failure = std::move(aborted).TakeError();
            }
        }
    }
    if (failure.has_value()) {
        return Result<void>::Err(std::move(*failure));
    }
    return Result<void>::Ok();
}

auto ProductUiHost::AbortActiveFrame() -> Result<void> {
    if (state_ != UiHostState::FrameActive || activeFrameSession_ == nullptr ||
        !activeFrameSession_->IsActive()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "EditorProductUiHost::AbortActiveFrame requires the active UI frame session",
            duct::ErrorSubsystem::Editor);
    }
    auto aborted = activeFrameSession_->Abort();
    if (aborted.IsErr()) {
        TransitionToFailed();
        return aborted;
    }
    state_ = UiHostState::Ready;
    return Result<void>::Ok();
}

auto ProductUiHost::RenderFinalizedFrame(rhi::CommandList& commandList, std::uint32_t frameSlot,
                                         render::FrameSerial renderSerial) -> Result<void> {
    if (state_ != UiHostState::Ready) {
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

auto ProductUiHost::BuildMultiViewportFrameGraph(
    frame_graph::Graph& frameGraph,
    std::span<const rhi::AcquiredPresentationTarget> acquiredTargets,
    rhi::FrameResourceContext frameResource, render::FrameSerial renderSerial,
    rhi::ClearColor clearColor, std::span<const frame_graph::ResourceHandle> sampledResources)
    -> Result<void> {
    if (state_ != UiHostState::Ready || !finalizedFrame_.has_value()) {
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

auto ProductUiHost::IsMultiViewportRequired() const noexcept -> bool {
    return generationLive_ && backend_ != nullptr && backend_->IsMultiViewportRequired();
}

auto ProductUiHost::OwnsSupplementalWindow(platform::WindowId window) const noexcept -> bool {
    return generationLive_ && backend_ != nullptr && backend_->OwnsSupplementalWindow(window);
}

auto ProductUiHost::CollectSupplementalTargets() const
    -> Result<std::vector<rhi::PresentationTargetHandle>> {
    return RequireBackend("CollectSupplementalPresentationTargets").AndThen([&](auto backend) {
        return backend->CollectSupplementalTargets();
    });
}

auto ProductUiHost::ProcessSupplementalFrameReport(
    const imgui_backend::SupplementalFrameReportView& report) -> Result<void> {
    return RequireBackend("ProcessSupplementalPresentationFrameReport").AndThen([&](auto backend) {
        return backend->ProcessSupplementalFrameReport(report);
    });
}

auto ProductUiHost::TakeSupplementalFaults()
    -> Result<std::vector<imgui_backend::SupplementalFault>> {
    return RequireBackend("TakeSupplementalPresentationFaults").AndThen([&](auto backend) {
        return backend->TakeSupplementalFaults();
    });
}

auto ProductUiHost::GetSupplementalDiagnostics() const
    -> Result<imgui_backend::SupplementalDiagnostics> {
    return RequireBackend("GetSupplementalPresentationDiagnostics").AndThen([&](auto backend) {
        return backend->GetSupplementalDiagnostics();
    });
}

auto ProductUiHost::ServiceSupplementalRetirements(rhi::PresentationRetirementServiceMode mode)
    -> Result<void> {
    return RequireBackend("ServiceSupplementalPresentationRetirements").AndThen([&](auto backend) {
        return backend->ServiceSupplementalRetirements(mode);
    });
}

auto ProductUiHost::QueryPlatformViewport(dgui::PlatformViewportId viewport) const
    -> Result<dgui::PlatformViewportInfo> {
    if (!viewport.IsValid()) {
        return Result<dgui::PlatformViewportInfo>::Err(
            ErrorCode::InvalidData,
            "EditorProductUiHost::QueryPlatformViewport requires a valid DGUI viewport",
            ErrorSubsystem::Editor);
    }
    auto backend = RequireBackend("QueryPlatformViewport");
    if (backend.IsErr()) {
        return Result<dgui::PlatformViewportInfo>::Err(std::move(backend).TakeError());
    }
    auto info = backend.Unwrap()->QueryPlatformViewport(
        imgui_backend::ImGuiPlatformViewportId{viewport.Value()});
    if (info.IsErr()) {
        return Result<dgui::PlatformViewportInfo>::Err(std::move(info).TakeError());
    }
    const auto& backendInfo = info.Unwrap();
    dgui::PlatformViewportInfo mapped{
        .id = viewport,
        .windowId = backendInfo.windowId,
        .kind = backendInfo.kind == imgui_backend::ImGuiPlatformViewportKind::Primary
                    ? dgui::PlatformViewportKind::Primary
                    : dgui::PlatformViewportKind::Auxiliary,
        .logicalWidth = backendInfo.logicalWidth,
        .logicalHeight = backendInfo.logicalHeight,
        .dpiScale = backendInfo.dpiScale,
        .active = backendInfo.active,
        .focused = backendInfo.focused,
        .maximized = backendInfo.maximized,
    };
    auto valid = dgui::ValidatePlatformViewportInfo(mapped);
    if (valid.IsErr()) {
        return Result<dgui::PlatformViewportInfo>::Err(std::move(valid).TakeError());
    }
    return Result<dgui::PlatformViewportInfo>::Ok(mapped);
}

auto ProductUiHost::ConfigureToolWindow(dgui::PlatformViewportId viewport,
                                        const platform::WindowSizeConstraints& sizeConstraints)
    -> Result<platform::WindowChromeCapabilities> {
    if (!viewport.IsValid()) {
        return Result<platform::WindowChromeCapabilities>::Err(
            ErrorCode::InvalidData,
            "EditorProductUiHost::ConfigureToolWindow requires a valid DGUI viewport",
            ErrorSubsystem::Editor);
    }
    return RequireBackend("ConfigureToolWindow").AndThen([&](auto backend) {
        return backend->ConfigureToolWindow(
            imgui_backend::ImGuiPlatformViewportId{viewport.Value()}, sizeConstraints);
    });
}

auto ProductUiHost::SubmitHitTestProvider(dgui::PlatformViewportId viewport,
                                          platform::WindowHitTestProvider provider)
    -> Result<void> {
    if (!viewport.IsValid()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorProductUiHost::SubmitHitTestProvider requires a valid DGUI viewport",
            ErrorSubsystem::Editor);
    }
    return RequireBackend("SubmitHitTestProvider").AndThen([&](auto backend) {
        return backend->SubmitHitTestProvider(
            imgui_backend::ImGuiPlatformViewportId{viewport.Value()}, std::move(provider));
    });
}

auto ProductUiHost::Minimize(dgui::PlatformViewportId viewport) -> Result<void> {
    if (!viewport.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorProductUiHost::Minimize requires a valid DGUI viewport",
                                 ErrorSubsystem::Editor);
    }
    return RequireBackend("Minimize").AndThen([&](auto backend) {
        return backend->Minimize(imgui_backend::ImGuiPlatformViewportId{viewport.Value()});
    });
}

auto ProductUiHost::ToggleMaximize(dgui::PlatformViewportId viewport) -> Result<void> {
    if (!viewport.IsValid()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorProductUiHost::MaximizeOrRestore requires a valid DGUI viewport",
            ErrorSubsystem::Editor);
    }
    return RequireBackend("MaximizeOrRestore").AndThen([&](auto backend) {
        return backend->ToggleMaximize(imgui_backend::ImGuiPlatformViewportId{viewport.Value()});
    });
}

auto ProductUiHost::SetRelativePointerMode(platform::WindowId window,
                                           platform::WindowRelativePointerMode mode)
    -> Result<void> {
    return RequireBackend("SetRelativePointerMode").AndThen([&](auto backend) {
        return backend->SetRelativePointerMode(window, mode);
    });
}

auto ProductUiHost::HandleFramebufferResized(std::uint32_t width, std::uint32_t height)
    -> Result<void> {
    if (state_ == UiHostState::Cold || state_ == UiHostState::RebuildPending ||
        state_ == UiHostState::Destroyed) {
        return Result<void>::Ok();
    }
    if (state_ == UiHostState::Failed) {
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

void ProductUiHost::NotifyPresentSucceeded(std::uint32_t width, std::uint32_t height) noexcept {
    resizeController_.NotifyPresentSucceeded(width, height);
}

auto ProductUiHost::RegisterTexture(rhi::TextureHandle texture, rhi::SamplerHandle sampler)
    -> Result<ui_runtime::UiTextureHandle> {
    return RequireBackend("RegisterTexture").AndThen([&](auto backend) {
        return backend->RegisterTexture(texture, sampler);
    });
}

auto ProductUiHost::RegisterTexture(ui_runtime::TextureRole role, rhi::TextureHandle texture,
                                    rhi::SamplerHandle sampler)
    -> Result<ui_runtime::UiTextureHandle> {
    DUCT_TRY_ASSIGN(const auto policy, UiRuntime().TexturePolicy().Role(role));
    // Optional Session roles may use unreserved capacity. The backend owns the total ceiling.
    if (policy.textureClass != ui_runtime::TextureClass::Session) {
        return Result<ui_runtime::UiTextureHandle>::Err(
            ErrorCode::InvalidData, "Dynamic UI texture registration requires a Session role",
            ErrorSubsystem::Editor);
    }
    return RegisterTexture(texture, sampler);
}

auto ProductUiHost::UpdateTextureForCurrentFrame(ui_runtime::UiTextureHandle handle,
                                                 rhi::TextureHandle texture,
                                                 rhi::SamplerHandle sampler,
                                                 std::uint32_t frameSlot) -> Result<void> {
    return RequireBackend("UpdateTextureForCurrentFrame").AndThen([&](auto backend) {
        return backend->UpdateTexture(handle, texture, sampler, frameSlot);
    });
}

auto ProductUiHost::RequestUnregisterTexture(ui_runtime::UiTextureHandle handle) -> Result<void> {
    if ((state_ != UiHostState::Ready && state_ != UiHostState::RebuildPending &&
         state_ != UiHostState::Failed) ||
        finalizedFrame_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorProductUiHost::RequestUnregisterTexture requires an idle "
                                 "host without finalized frame",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!generationLive_ || backend_ == nullptr) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "Texture cleanup requires a live UI generation",
                                 ErrorSubsystem::Editor);
    }
    // Failed/rebuilding hosts cannot draw, but their registered resources still need retirement.
    // Keep the state terminal/frozen; the backend retains its active-frame and in-flight guards.
    return backend_->RequestUnregisterTexture(handle);
}

auto ProductUiHost::InputCaptureState() const -> Result<imgui_backend::InputCaptureState> {
    return RequireBackend("InputCaptureState").AndThen([&](auto backend) {
        return backend->InputCaptureState();
    });
}

auto ProductUiHost::ResolveScaleEnvironment(platform::Window& window, float userScale) const
    -> Result<ui_runtime::ScaleEnvironment> {
    auto pixelDensity = window.GetPixelDensity();
    if (pixelDensity.IsErr()) {
        return duct::PropagateError(std::move(pixelDensity).TakeError(),
                                    "EditorProductUiHost pixel density");
    }
    return ui_runtime::MakeScaleEnvironment(pixelDensity.Unwrap(), userScale);
}

auto ProductUiHost::WouldScaleChange(float userScale,
                                     std::optional<float> notifiedDisplayScale) const
    -> Result<bool> {
    if (!generationLive_) {
        return Result<bool>::Err(ErrorCode::NotInitialized,
                                 "EditorProductUiHost has no live scale generation",
                                 duct::ErrorSubsystem::Editor);
    }
    return detail::ShouldRequestUiScaleRebuild(displayScale_, scaleEnvironment_.userScale,
                                               userScale, notifiedDisplayScale);
}

auto ProductUiHost::RequestScaleRebuild(platform::Window& window, float userScale,
                                        std::optional<float> notifiedDisplayScale) -> Result<void> {
    if (state_ != UiHostState::Ready || finalizedFrame_.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "EditorProductUiHost::RequestScaleRebuild requires Ready state without finalized frame",
            duct::ErrorSubsystem::Editor);
    }
    auto requested = ResolveScaleEnvironment(window, userScale);
    if (requested.IsErr()) {
        return Result<void>::Err(std::move(requested).TakeError());
    }
    auto policy = detail::ShouldRequestUiScaleRebuild(displayScale_, scaleEnvironment_.userScale,
                                                      userScale, notifiedDisplayScale);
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
    state_ = UiHostState::RebuildPending;
    return Result<void>::Ok();
}

auto ProductUiHost::RebuildAfterDrain(app::EngineContext& engine) -> Result<void> {
    if (state_ != UiHostState::RebuildPending || finalizedFrame_.has_value()) {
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
    DestroyGenerationAfterDrain();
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
    state_ = UiHostState::Ready;
    return Result<void>::Ok();
}

auto ProductUiHost::ShutdownAfterDrain(app::EngineContext& engine) -> Result<void> {
    (void)engine;
    if (state_ == UiHostState::Destroyed) {
        return Result<void>::Ok();
    }
    if (state_ == UiHostState::FrameActive || finalizedFrame_.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "EditorProductUiHost::ShutdownAfterDrain requires no active or finalized UI frame",
            duct::ErrorSubsystem::Editor);
    }
    if (generationLive_) {
        DestroyGenerationAfterDrain();
    }
    displayScale_ = 0.0F;
    requestedDisplayScale_.reset();
    primaryWindow_.reset();
    state_ = UiHostState::Destroyed;
    return Result<void>::Ok();
}

auto ProductUiHost::IsInitialized() const noexcept -> bool {
    return IsUsableState(state_);
}

auto ProductUiHost::State() const noexcept -> UiHostState {
    return state_;
}

auto ProductUiHost::ScaleEnvironment() const noexcept -> const ui_runtime::ScaleEnvironment& {
    return scaleEnvironment_;
}

auto ProductUiHost::HasLiveGeneration() const noexcept -> bool {
    return generationLive_;
}

auto ProductUiHost::UiRuntime() noexcept -> ui_runtime::Runtime& {
    return uiRuntime_;
}

auto ProductUiHost::Runtime() noexcept -> dgui::Runtime& {
    return dguiRuntime_;
}

auto ProductUiHost::InitializeGeneration(app::EngineContext& engine) -> Result<void> {
    if (engine.rhiDevice == nullptr || engine.window == nullptr) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "EditorProductUiHost requires RHI device and window",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!backend_) {
        backend_ = std::make_unique<imgui_backend::ImGuiBackend>();
    }

    ui_runtime::ScaleEnvironment requestedScale;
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
        InitializeProductUiBackend(*backend_, engine, desc_.framesInFlight, desc_.shaderDir,
                                   desc_.ownerName, desc_.backendOptions, requestedScale);
    if (backendInfo.IsErr()) {
        return Result<void>::Err(std::move(backendInfo).TakeError());
    }
    const auto& info = backendInfo.Unwrap();
    ui_runtime::RuntimeDesc runtimeDesc{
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

void ProductUiHost::DestroyGenerationAfterDrain() {
    if (!generationLive_) {
        return;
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
}

void ProductUiHost::RollbackPartialGeneration() noexcept {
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

void ProductUiHost::OnFrameSlotRetired(render::FrameSlot, render::FrameSerial serial) {
    if (backend_ == nullptr || serial.value == 0) {
        std::terminate();
    }
    backend_->NotifyRenderFrameRetired(serial.value);
}

void ProductUiHost::OnFrameSlotCanceled(render::FrameSlot, render::FrameSerial serial) {
    if (backend_ == nullptr || serial.value == 0) {
        std::terminate();
    }
    backend_->NotifyRenderFrameCanceled(serial.value);
}

auto ProductUiHost::RequireBackend(std::string_view operation) const
    -> Result<imgui_backend::ImGuiBackend*> {
    if (state_ == UiHostState::Cold) {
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

void ProductUiHost::TransitionToFailed() noexcept {
    state_ = UiHostState::Failed;
}

} // namespace duct::editor
