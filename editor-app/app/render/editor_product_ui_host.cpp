#include "editor_product_ui_host.h"

#include "editor_product_ui_backend.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/error_code.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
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
    if (desc.shaderDir.empty() || desc.ownerName.empty() || desc.framesInFlight == 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorProductUiHost::Initialize requires shaderDir, ownerName, and framesInFlight",
            duct::ErrorSubsystem::Editor);
    }

    desc_ = desc;
    auto initialized = InitializeGeneration(engine);
    if (initialized.IsErr()) {
        RollbackPartialGeneration(engine);
        desc_ = EditorProductUiHostDesc{};
        generation_ = 0;
        requestedDpiScale_ = 0.0F;
        state_ = EditorUiHostState::Cold;
        return initialized;
    }
    generation_ = 1;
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
    resizeController_.HandleEvent(event);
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
    auto finalized = session.End();
    if (finalized.IsErr()) {
        TransitionToFailed();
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

auto EditorProductUiHost::PrepareFrameGraph(frame_graph::FrameGraphBuilder& builder,
                                            std::uint32_t frameSlot)
    -> Result<EditorProductUiFrameGraphResources> {
    auto backend = RequireBackend("PrepareFrameGraph");
    if (backend.IsErr()) {
        return Result<EditorProductUiFrameGraphResources>::Err(std::move(backend).TakeError());
    }
    auto prepared = resizeController_.PrepareFrameGraph(builder, *backend.Unwrap(), frameSlot);
    if (prepared.IsErr()) {
        return Result<EditorProductUiFrameGraphResources>::Err(std::move(prepared).TakeError());
    }
    return Result<EditorProductUiFrameGraphResources>::Ok(EditorProductUiFrameGraphResources{
        .sampledResizeSnapshot = prepared.Unwrap().sampledSnapshot,
    });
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

auto EditorProductUiHost::AppendResizeCapturePass(frame_graph::FrameGraphBuilder& builder,
                                                  frame_graph::ResourceHandle backbuffer,
                                                  std::uint32_t width, std::uint32_t height)
    -> Result<void> {
    if (state_ != EditorUiHostState::Ready) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "EditorProductUiHost::AppendResizeCapturePass requires Ready state",
            duct::ErrorSubsystem::Editor);
    }
    if (backbuffer == frame_graph::kInvalidResourceHandle || width == 0 || height == 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorProductUiHost::AppendResizeCapturePass requires a valid backbuffer and extent",
            duct::ErrorSubsystem::Editor);
    }
    return resizeController_.AppendCapturePass(builder, backbuffer, width, height);
}

auto EditorProductUiHost::HandleFramebufferResized(rhi::RHIDevice& device, platform::Window& window,
                                                   std::uint32_t width, std::uint32_t height,
                                                   rhi::Format format) -> Result<void> {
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
    if (width == 0 || height == 0 || format == rhi::Format::Undefined) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorProductUiHost::HandleFramebufferResized requires a valid extent and format",
            duct::ErrorSubsystem::Editor);
    }
    return resizeController_.OnFramebufferResized(device, window, width, height, format);
}

void EditorProductUiHost::NotifyPresentSucceeded() noexcept {
    resizeController_.NotifyPresentSucceeded();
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

auto EditorProductUiHost::FontResolver() noexcept -> ui_theme::IUiFontResolver& {
    if (!IsUsableState(state_) || !generationLive_ || backend_ == nullptr) {
        Fatal("EditorProductUiHost",
              "FontResolver requires a live Ready or FrameActive host; current state is " +
                  std::string(StateName(state_)));
    }
    return backend_->GetFontResolver();
}

auto EditorProductUiHost::RequestDpiRebuild(float newDpiScale) -> Result<void> {
    if (state_ != EditorUiHostState::Ready || finalizedFrame_.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "EditorProductUiHost::RequestDpiRebuild requires Ready state without finalized frame",
            duct::ErrorSubsystem::Editor);
    }
    if (!std::isfinite(newDpiScale) || newDpiScale <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorProductUiHost::RequestDpiRebuild requires finite DPI",
                                 duct::ErrorSubsystem::Editor);
    }
    requestedDpiScale_ = newDpiScale;
    state_ = EditorUiHostState::RebuildPending;
    return Result<void>::Ok();
}

auto EditorProductUiHost::RebuildAfterDrain(app::EngineContext& engine, float dpiScale)
    -> Result<void> {
    if (state_ != EditorUiHostState::RebuildPending || finalizedFrame_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorProductUiHost::RebuildAfterDrain requires RebuildPending "
                                 "without finalized frame",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!std::isfinite(dpiScale) || dpiScale <= 0.0F ||
        (requestedDpiScale_ > 0.0F && std::abs(requestedDpiScale_ - dpiScale) > 0.01F)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorProductUiHost::RebuildAfterDrain DPI does not match request",
            duct::ErrorSubsystem::Editor);
    }
    auto destroyed = DestroyGenerationAfterDrain(engine);
    if (destroyed.IsErr()) {
        return destroyed;
    }
    auto initialized = InitializeGeneration(engine);
    if (initialized.IsErr()) {
        RollbackPartialGeneration(engine);
        requestedDpiScale_ = 0.0F;
        TransitionToFailed();
        return initialized;
    }
    ++generation_;
    if (generation_ == 0) {
        generation_ = 1;
    }
    requestedDpiScale_ = 0.0F;
    state_ = EditorUiHostState::Ready;
    return Result<void>::Ok();
}

auto EditorProductUiHost::HasPendingResizeCommit() const noexcept -> bool {
    return resizeController_.HasPendingQuiescentCommit();
}

auto EditorProductUiHost::CommitPendingResizeAfterDrain() -> Result<void> {
    if (state_ != EditorUiHostState::Ready || finalizedFrame_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorProductUiHost::CommitPendingResizeAfterDrain requires "
                                 "Ready state without finalized frame",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!resizeController_.HasPendingQuiescentCommit()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "EditorProductUiHost::CommitPendingResizeAfterDrain requires a pending resize",
            duct::ErrorSubsystem::Editor);
    }
    auto backend = RequireBackend("CommitPendingResizeAfterDrain");
    if (backend.IsErr()) {
        return Result<void>::Err(std::move(backend).TakeError());
    }
    return resizeController_.CommitPendingAfterDrain(*backend.Unwrap());
}

auto EditorProductUiHost::ShutdownAfterDrain(app::EngineContext& engine) -> Result<void> {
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
        auto destroyed = DestroyGenerationAfterDrain(engine);
        if (destroyed.IsErr()) {
            return destroyed;
        }
    }
    state_ = EditorUiHostState::Destroyed;
    return Result<void>::Ok();
}

auto EditorProductUiHost::IsInitialized() const noexcept -> bool {
    return IsUsableState(state_);
}

auto EditorProductUiHost::State() const noexcept -> EditorUiHostState {
    return state_;
}

auto EditorProductUiHost::DpiScale() const noexcept -> float {
    return dpiScale_;
}

auto EditorProductUiHost::Generation() const noexcept -> std::uint64_t {
    return generation_;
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

    auto backendInfo = InitializeEditorProductUiBackend(*backend_, engine, desc_.framesInFlight,
                                                        desc_.shaderDir, desc_.ownerName);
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
        .dpiScale = info.dpiScale,
    };
    auto runtime = uiRuntime_.Initialize(runtimeDesc);
    if (runtime.IsErr()) {
        backend_->Shutdown();
        return duct::PropagateError(std::move(runtime).TakeError(),
                                    "EditorProductUiHost UI runtime");
    }

    auto swapchain = engine.rhiDevice->GetSwapchain();
    if (swapchain.IsErr()) {
        uiRuntime_.Reset();
        backend_->Shutdown();
        return Result<void>::Err(std::move(swapchain).TakeError());
    }
    auto resize = resizeController_.Initialize(*engine.rhiDevice, *backend_, *engine.window,
                                               swapchain.Unwrap().get().GetFormat());
    if (resize.IsErr()) {
        uiRuntime_.Reset();
        backend_->Shutdown();
        return duct::PropagateError(std::move(resize).TakeError(), "EditorProductUiHost resize");
    }
    dpiScale_ = info.dpiScale;
    generationLive_ = true;
    return Result<void>::Ok();
}

auto EditorProductUiHost::DestroyGenerationAfterDrain(app::EngineContext& engine) -> Result<void> {
    if (!generationLive_) {
        return Result<void>::Ok();
    }
    if (engine.rhiDevice == nullptr) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "EditorProductUiHost destroy requires RHI device",
                                 duct::ErrorSubsystem::Editor);
    }
    resizeController_.ShutdownAfterDrain(*engine.rhiDevice);
    if (backend_) {
        backend_->Shutdown();
    }
    dguiRuntime_.Reset();
    uiRuntime_.Reset();
    finalizedFrame_.reset();
    dpiScale_ = 1.0F;
    generationLive_ = false;
    return Result<void>::Ok();
}

void EditorProductUiHost::RollbackPartialGeneration(app::EngineContext& engine) noexcept {
    if (engine.rhiDevice != nullptr) {
        resizeController_.ShutdownAfterDrain(*engine.rhiDevice);
    }
    if (backend_) {
        backend_->Shutdown();
    }
    dguiRuntime_.Reset();
    uiRuntime_.Reset();
    finalizedFrame_.reset();
    dpiScale_ = 1.0F;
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
