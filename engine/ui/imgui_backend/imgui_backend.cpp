#include "imgui_backend.h"

#include "imgui_backend_fault_injection_internal.h"

#include "imgui_context.h"
#include "imgui_font_atlas.h"
#include "imgui_font_registry.h"
#include "imgui_platform_input.h"
#include "imgui_rhi_renderer.h"
#include "imgui_texture_asset.h"
#include "imgui_texture_registry.h"
#include "imgui_viewport_backend.h"

#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/platform/event.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_rendering.h"

#include <imgui.h>

#include <exception>
#include <memory>
#include <string>
#include <utility>

namespace duct::imgui_backend {

auto ResolveRequiredMultiViewportSurfaceIntent(rhi::Backend backend)
    -> Result<platform::WindowSurfaceIntent> {
    switch (backend) {
    case rhi::Backend::Vulkan:
        return Result<platform::WindowSurfaceIntent>::Ok(
            platform::WindowSurfaceIntent::VulkanSurface);
    case rhi::Backend::D3D12:
        return Result<platform::WindowSurfaceIntent>::Ok(
            platform::WindowSurfaceIntent::NativeHandleOnly);
    }
    return Result<platform::WindowSurfaceIntent>::Err(
        ErrorCode::InvalidData, "Unknown RHI backend for required ImGui multi-viewport surface",
        ErrorSubsystem::Editor);
}

struct ImGuiBackend::Impl {
    bool initialized_ = false;
    bool frameStarted_ = false;
    ImGuiContextOwner context_{};
    ImGuiPlatformInput input_{};
    ImGuiViewportBackend viewports_{};
    ImGuiFontRegistry fontRegistry_{};
    ImGuiFontAtlas fontAtlas_{};
    std::vector<std::unique_ptr<ImGuiTextureAsset>> iconAtlases_{};
    ImGuiTextureRegistry registry_{};
    ImGuiRhiRenderer renderer_{};
    UiTextureHandle fontTextureId_{};
    std::vector<UiTextureHandle> iconAtlasTextureIds_{};
    std::uint64_t nextFrameSerial_ = 1;
    ui_runtime::UiHostFrameToken activeFrame_{};
    UiBackendFinalizedFrameToken finalizedFrame_{};
    std::optional<ImGuiRhiRenderer::PreparedBatchToken> preparedViewportBatch_{};
};

namespace {
constexpr log::Category kLogCategory{"ImGuiBackend"};

[[nodiscard]] auto LoadAndRegisterTexture(rhi::RHIDevice& device, ImGuiTextureRegistry& registry,
                                          ImGuiTextureAsset& asset, const std::string& path,
                                          const std::string& debugName, rhi::Format format)
    -> Result<UiTextureHandle> {
    auto loadResult = asset.LoadPngRgba8(device, path, debugName, format);
    if (loadResult.IsErr()) {
        return Result<UiTextureHandle>::Err(std::move(loadResult).TakeError());
    }

    auto idResult = registry.Register(asset.GetTexture(), asset.GetSampler());
    if (idResult.IsErr()) {
        asset.Shutdown();
        return Result<UiTextureHandle>::Err(std::move(idResult).TakeError());
    }
    return idResult;
}

void ShutdownTextureAssets(std::vector<std::unique_ptr<ImGuiTextureAsset>>& assets) noexcept {
    for (auto it = assets.rbegin(); it != assets.rend(); ++it) {
        (*it)->Shutdown();
    }
    assets.clear();
}
} // namespace

ImGuiBackend::ImGuiBackend() noexcept : impl_(std::make_unique<Impl>()) {}

ImGuiBackend::~ImGuiBackend() {
    Shutdown();
}

auto ImGuiBackend::Initialize(const ImGuiBackendDesc& desc) -> Result<void> {
    if (impl_->initialized_) {
        return Result<void>::Err(ErrorCode::InvalidState, "ImGuiBackend already initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc.device == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "ImGuiBackendDesc.device is null",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc.framesInFlight == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ImGuiBackendDesc.framesInFlight must be >= 1",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc.colorFormat == rhi::Format::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ImGuiBackendDesc.colorFormat is Undefined",
                                 duct::ErrorSubsystem::Editor);
    }

    // 1. Context (must exist before any ImGui:: calls).
    auto ctxResult = impl_->context_.Create();
    if (ctxResult.IsErr()) {
        return ctxResult;
    }

    // 2. Platform input bridge (sets backend platform flags on the IO).
    auto inputResult =
        impl_->input_.Initialize(impl_->context_.Get(), impl_->viewports_.SharedPlatformState(),
                                 desc.multiViewportPolicy == MultiViewportPolicy::Required);
    if (inputResult.IsErr()) {
        impl_->context_.Destroy();
        return inputResult;
    }

    // 3. Optional PlatformIO/RendererIO viewport adapter. Required mode
    // validates the complete Platform/RHI contract before advertising flags.
    auto viewportResult = impl_->viewports_.Initialize(impl_->context_.Get(), desc);
    if (viewportResult.IsErr()) {
        impl_->input_.Shutdown();
        impl_->context_.Destroy();
        return viewportResult;
    }

    // 4. Optional asset-backed fonts. Backend-only tests may omit this and keep
    // ImGui's default atlas behavior; product/lab paths must provide real fonts.
    if (!desc.fontAssets.empty()) {
        auto fontResult =
            impl_->fontRegistry_.AddFontAssets(impl_->context_.Get(), desc.fontAssets);
        if (fontResult.IsErr()) {
            impl_->fontRegistry_.Clear();
            impl_->viewports_.Shutdown();
            impl_->input_.Shutdown();
            impl_->context_.Destroy();
            return fontResult;
        }
    }

    // 5. Texture registry (bind group layout + per-frame bind groups).
    //    The registry validates zero and overflow.
    auto registryResult = impl_->registry_.Initialize(*desc.device, desc.framesInFlight,
                                                      desc.textureBudget.maxTextures);
    if (registryResult.IsErr()) {
        impl_->fontRegistry_.Clear();
        impl_->viewports_.Shutdown();
        impl_->input_.Shutdown();
        impl_->context_.Destroy();
        return registryResult;
    }

    // 6. Font atlas upload (builds io.Fonts and creates texture+sampler).
    auto atlasResult = impl_->fontAtlas_.Build(*desc.device, impl_->context_.Get());
    if (atlasResult.IsErr()) {
        impl_->registry_.Shutdown();
        impl_->fontRegistry_.Clear();
        impl_->viewports_.Shutdown();
        impl_->input_.Shutdown();
        impl_->context_.Destroy();
        return atlasResult;
    }

    // 7. Register the font atlas as the first Duct texture handle and bind it internally.
    auto fontIdResult =
        impl_->registry_.Register(impl_->fontAtlas_.GetTexture(), impl_->fontAtlas_.GetSampler());
    if (fontIdResult.IsErr()) {
        impl_->fontAtlas_.Shutdown();
        impl_->registry_.Shutdown();
        impl_->fontRegistry_.Clear();
        impl_->viewports_.Shutdown();
        impl_->input_.Shutdown();
        impl_->context_.Destroy();
        return Result<void>::Err(std::move(fontIdResult).TakeError());
    }
    impl_->fontTextureId_ = fontIdResult.Unwrap();

    ImGui::SetCurrentContext(impl_->context_.Get());
    ImGui::GetIO().Fonts->SetTexID(static_cast<ImTextureID>(impl_->fontTextureId_.Pack()));

    // 8. Optional ordered editor icon atlases upload/register. Product/editor
    // runtime requires these descriptors; backend-only tests may omit them.
    impl_->iconAtlases_.reserve(desc.iconAtlasPaths.size());
    impl_->iconAtlasTextureIds_.reserve(desc.iconAtlasPaths.size());
    for (std::size_t i = 0; i < desc.iconAtlasPaths.size(); ++i) {
        auto atlas = std::make_unique<ImGuiTextureAsset>();
        const std::string debugName = "DuctEditorIconAtlas" + std::to_string(i);
        auto iconIdResult =
            LoadAndRegisterTexture(*desc.device, impl_->registry_, *atlas, desc.iconAtlasPaths[i],
                                   debugName, rhi::Format::R8G8B8A8_SRGB);
        if (iconIdResult.IsErr()) {
            ShutdownTextureAssets(impl_->iconAtlases_);
            impl_->iconAtlasTextureIds_.clear();
            impl_->fontAtlas_.Shutdown();
            impl_->registry_.Shutdown();
            impl_->fontRegistry_.Clear();
            impl_->viewports_.Shutdown();
            impl_->input_.Shutdown();
            impl_->context_.Destroy();
            return Result<void>::Err(std::move(iconIdResult).TakeError());
        }
        impl_->iconAtlasTextureIds_.push_back(iconIdResult.Unwrap());
        impl_->iconAtlases_.push_back(std::move(atlas));
    }

    // 9. Renderer (pipeline + per-frame buffers).
    auto rendererResult = impl_->renderer_.Initialize(
        *desc.device, impl_->registry_, desc.shaderDir, desc.colorFormat, desc.framesInFlight);
    if (rendererResult.IsErr()) {
        ShutdownTextureAssets(impl_->iconAtlases_);
        impl_->iconAtlasTextureIds_.clear();
        impl_->fontAtlas_.Shutdown();
        impl_->registry_.Shutdown();
        impl_->fontRegistry_.Clear();
        impl_->viewports_.Shutdown();
        impl_->input_.Shutdown();
        impl_->context_.Destroy();
        return rendererResult;
    }

    impl_->initialized_ = true;
    DUCT_LOG_INFO(kLogCategory, "ImGui backend initialized (font texture handle index=%u)",
                  impl_->fontTextureId_.index);
    return Result<void>::Ok();
}

void ImGuiBackend::Shutdown() noexcept {
    if (!impl_->initialized_) {
        return;
    }
    // Reverse construction order; context destroyed last so IO is valid during
    // the platform-input teardown.  Make our context current first: impl_->input_.Shutdown()
    // touches ImGui::GetIO(), which must resolve to this backend's context rather
    // than whatever was last set globally (matters for multi-context / tests).
    ImGui::SetCurrentContext(impl_->context_.Get());
    if (impl_->frameStarted_) {
        ImGui::EndFrame();
    }
    if (impl_->preparedViewportBatch_.has_value()) {
        auto finished = impl_->renderer_.FinishPreparedBatch(*impl_->preparedViewportBatch_);
        if (finished.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(kLogCategory, finished.GetError());
        }
        impl_->preparedViewportBatch_.reset();
    }
    // Destroy auxiliary targets/windows while the context, renderer ownership
    // state and RHI device are still alive. Native Window destruction is gated
    // by presentation-retirement proof inside the viewport backend.
    impl_->viewports_.Shutdown();
    impl_->renderer_.Shutdown();
    ShutdownTextureAssets(impl_->iconAtlases_);
    impl_->fontAtlas_.Shutdown();
    impl_->registry_.Shutdown();
    impl_->fontRegistry_.Clear();
    impl_->input_.Shutdown();
    impl_->context_.Destroy();
    impl_->iconAtlasTextureIds_.clear();
    impl_->fontTextureId_ = UiTextureHandle{};
    impl_->frameStarted_ = false;
    impl_->activeFrame_ = ui_runtime::UiHostFrameToken{};
    impl_->finalizedFrame_ = UiBackendFinalizedFrameToken{};
    impl_->preparedViewportBatch_.reset();
    impl_->initialized_ = false;
}

auto ImGuiBackend::ProcessEvent(const platform::Event& event) -> Result<void> {
    if (!impl_->initialized_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "ImGuiBackend not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    ImGui::SetCurrentContext(impl_->context_.Get());
    auto viewportResult = impl_->viewports_.ProcessEvent(event);
    if (viewportResult.IsErr()) {
        return viewportResult;
    }
    return impl_->input_.ProcessEvent(event);
}

auto ImGuiBackend::BeginFrame(platform::Window& window, float deltaSeconds)
    -> Result<ui_runtime::UiHostFrameToken> {
    if (!impl_->initialized_) {
        return Result<ui_runtime::UiHostFrameToken>::Err(ErrorCode::NotInitialized,
                                                         "ImGuiBackend not initialized",
                                                         duct::ErrorSubsystem::Editor);
    }
    if (impl_->frameStarted_ || impl_->activeFrame_.IsValid() || impl_->finalizedFrame_.IsValid()) {
        return Result<ui_runtime::UiHostFrameToken>::Err(
            ErrorCode::InvalidState, "ImGuiBackend::BeginFrame called while a frame is active",
            duct::ErrorSubsystem::Editor);
    }
    ImGui::SetCurrentContext(impl_->context_.Get());
    impl_->renderer_.CollectDeferredBuffersAtSafePoint();

    auto metrics = impl_->input_.NewFrame(window, deltaSeconds);
    if (metrics.IsErr()) {
        return Result<ui_runtime::UiHostFrameToken>::Err(std::move(metrics).TakeError());
    }
    auto pointer = impl_->viewports_.UpdatePointerState(impl_->input_, window);
    if (pointer.IsErr()) {
        return Result<ui_runtime::UiHostFrameToken>::Err(std::move(pointer).TakeError());
    }
    ImGui::NewFrame();
    impl_->frameStarted_ = true;
    if (impl_->nextFrameSerial_ == 0) {
        impl_->nextFrameSerial_ = 1;
    }
    impl_->activeFrame_ = ui_runtime::UiHostFrameToken{impl_->nextFrameSerial_++};
    return Result<ui_runtime::UiHostFrameToken>::Ok(impl_->activeFrame_);
}

auto ImGuiBackend::EndFrame(platform::Window& window, ui_runtime::UiHostFrameToken token)
    -> Result<UiBackendFinalizedFrameToken> {
    if (!impl_->initialized_) {
        return Result<UiBackendFinalizedFrameToken>::Err(ErrorCode::NotInitialized,
                                                         "ImGuiBackend not initialized",
                                                         duct::ErrorSubsystem::Editor);
    }
    if (!impl_->frameStarted_ || token != impl_->activeFrame_) {
        return Result<UiBackendFinalizedFrameToken>::Err(
            ErrorCode::InvalidState, "ImGuiBackend::EndFrame token does not match active frame",
            duct::ErrorSubsystem::Editor);
    }
    ImGui::SetCurrentContext(impl_->context_.Get());

    ImGui::Render();
    impl_->frameStarted_ = false;

    // UpdatePlatformWindows owns creation/update only. Duct's frame transaction
    // remains the sole renderer/presenter for every viewport.
    auto viewportResult = impl_->viewports_.UpdateAfterRender();
    // Reconcile IME after Render so the callback has this frame's focused viewport.
    auto imeResult = impl_->viewports_.IsRequired() ? impl_->viewports_.UpdateImeState(window)
                                                    : impl_->input_.UpdateImeState(window);
    if (viewportResult.IsErr()) {
        if (imeResult.IsErr()) {
            DUCT_LOG_WARN(kLogCategory, "ImGuiBackend::EndFrame also failed to update IME: %s",
                          std::string(imeResult.GetError().Message()).c_str());
        }
        impl_->activeFrame_ = ui_runtime::UiHostFrameToken{};
        impl_->finalizedFrame_ = UiBackendFinalizedFrameToken{};
        return Result<UiBackendFinalizedFrameToken>::Err(std::move(viewportResult).TakeError());
    }
    if (imeResult.IsErr()) {
        impl_->activeFrame_ = ui_runtime::UiHostFrameToken{};
        impl_->finalizedFrame_ = UiBackendFinalizedFrameToken{};
        return Result<UiBackendFinalizedFrameToken>::Err(std::move(imeResult).TakeError());
    }
    impl_->activeFrame_ = ui_runtime::UiHostFrameToken{};
    impl_->finalizedFrame_ = UiBackendFinalizedFrameToken{token.Serial()};
    return Result<UiBackendFinalizedFrameToken>::Ok(impl_->finalizedFrame_);
}

auto ImGuiBackend::AbortFrame(ui_runtime::UiHostFrameToken token) -> Result<void> {
    if (!impl_->initialized_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "ImGuiBackend not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!impl_->frameStarted_ || token != impl_->activeFrame_) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "ImGuiBackend::AbortFrame token does not match active frame",
                                 duct::ErrorSubsystem::Editor);
    }
    ImGui::SetCurrentContext(impl_->context_.Get());
    ImGui::EndFrame();
    auto viewportResult = impl_->viewports_.UpdateAfterRender();
    impl_->frameStarted_ = false;
    impl_->activeFrame_ = ui_runtime::UiHostFrameToken{};
    impl_->finalizedFrame_ = UiBackendFinalizedFrameToken{};
    return viewportResult;
}

auto ImGuiBackend::DiscardFinalizedFrame(UiBackendFinalizedFrameToken token) -> Result<void> {
    if (!impl_->initialized_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "ImGuiBackend not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (impl_->frameStarted_ || token != impl_->finalizedFrame_) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ImGuiBackend::DiscardFinalizedFrame token does not match finalized frame",
            duct::ErrorSubsystem::Editor);
    }
    impl_->finalizedFrame_ = UiBackendFinalizedFrameToken{};
    return Result<void>::Ok();
}

auto ImGuiBackend::Render(rhi::RHICommandList& commandList, std::uint32_t frameSlot,
                          UiBackendFinalizedFrameToken token, std::uint64_t renderFrameSerial)
    -> Result<void> {
    if (!impl_->initialized_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "ImGuiBackend not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (renderFrameSerial == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ImGuiBackend::Render requires a non-zero render frame serial",
                                 duct::ErrorSubsystem::Editor);
    }
    if (impl_->frameStarted_ || token != impl_->finalizedFrame_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ImGuiBackend::Render token does not match finalized frame",
                                 duct::ErrorSubsystem::Editor);
    }
    if (impl_->viewports_.IsRequired()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Required multi-viewport frames must use BuildMultiViewportFrameGraph",
            duct::ErrorSubsystem::Editor);
    }
    ImGui::SetCurrentContext(impl_->context_.Get());
    impl_->finalizedFrame_ = UiBackendFinalizedFrameToken{};
    return impl_->renderer_.Render(commandList, ImGui::GetDrawData(), frameSlot, renderFrameSerial);
}

auto ImGuiBackend::RegisterTexture(rhi::TextureHandle texture, rhi::SamplerHandle sampler)
    -> Result<UiTextureHandle> {
    if (!impl_->initialized_) {
        return Result<UiTextureHandle>::Err(ErrorCode::NotInitialized,
                                            "ImGuiBackend not initialized",
                                            duct::ErrorSubsystem::Editor);
    }
    return impl_->registry_.Register(texture, sampler);
}

auto ImGuiBackend::UpdateTexture(UiTextureHandle id, rhi::TextureHandle texture,
                                 rhi::SamplerHandle sampler, std::uint32_t currentFrameSlot)
    -> Result<void> {
    if (!impl_->initialized_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "ImGuiBackend not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    return impl_->registry_.Update(id, texture, sampler, currentFrameSlot);
}

auto ImGuiBackend::ReplaceTextureAfterDrain(UiTextureHandle id, rhi::TextureHandle texture,
                                            rhi::SamplerHandle sampler) -> Result<void> {
    if (!impl_->initialized_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "ImGuiBackend not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (impl_->frameStarted_ || impl_->activeFrame_.IsValid() || impl_->finalizedFrame_.IsValid()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ImGuiBackend::ReplaceTextureAfterDrain requires no active or finalized UI frame",
            duct::ErrorSubsystem::Editor);
    }
    return impl_->registry_.ReplaceAllSlotsAfterDrain(id, texture, sampler);
}

auto ImGuiBackend::RequestUnregisterTexture(UiTextureHandle id) -> Result<void> {
    if (!impl_->initialized_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "ImGuiBackend not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (impl_->frameStarted_ || impl_->activeFrame_.IsValid() || impl_->finalizedFrame_.IsValid()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ImGuiBackend::RequestUnregisterTexture requires no active or finalized UI frame",
            duct::ErrorSubsystem::Editor);
    }
    if (id == impl_->fontTextureId_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ImGuiBackend cannot unregister the font atlas texture",
                                 duct::ErrorSubsystem::Editor);
    }
    for (const UiTextureHandle iconId : impl_->iconAtlasTextureIds_) {
        if (id == iconId) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ImGuiBackend cannot unregister an icon atlas texture",
                                     duct::ErrorSubsystem::Editor);
        }
    }
    return impl_->registry_.RequestUnregister(id);
}

void ImGuiBackend::NotifyRenderFrameRetired(std::uint64_t renderFrameSerial) noexcept {
    if (!impl_->initialized_) {
        std::terminate();
    }
    impl_->registry_.NotifyRenderFrameRetired(renderFrameSerial);
}

void ImGuiBackend::NotifyRenderFrameCanceled(std::uint64_t renderFrameSerial) noexcept {
    if (!impl_->initialized_) {
        std::terminate();
    }
    impl_->registry_.NotifyRenderFrameCanceled(renderFrameSerial);
    if (impl_->preparedViewportBatch_.has_value()) {
        auto finished = impl_->renderer_.FinishPreparedBatch(*impl_->preparedViewportBatch_);
        if (finished.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(kLogCategory, finished.GetError());
        }
        impl_->preparedViewportBatch_.reset();
    }
}

auto ImGuiBackend::GetIconAtlasInfos() const -> Result<std::vector<UiIconAtlasInfo>> {
    if (!impl_->initialized_) {
        return Result<std::vector<UiIconAtlasInfo>>::Err(ErrorCode::NotInitialized,
                                                         "ImGuiBackend not initialized",
                                                         duct::ErrorSubsystem::Editor);
    }
    if (impl_->iconAtlases_.empty() ||
        impl_->iconAtlases_.size() != impl_->iconAtlasTextureIds_.size()) {
        return Result<std::vector<UiIconAtlasInfo>>::Err(ErrorCode::InvalidData,
                                                         "ImGuiBackend icon atlases are not loaded",
                                                         duct::ErrorSubsystem::Editor);
    }

    std::vector<UiIconAtlasInfo> infos;
    infos.reserve(impl_->iconAtlases_.size());
    for (std::size_t i = 0; i < impl_->iconAtlases_.size(); ++i) {
        infos.push_back(UiIconAtlasInfo{
            .texture = impl_->iconAtlasTextureIds_[i],
            .width = impl_->iconAtlases_[i]->GetWidth(),
            .height = impl_->iconAtlases_[i]->GetHeight(),
        });
    }
    return Result<std::vector<UiIconAtlasInfo>>::Ok(std::move(infos));
}

auto ImGuiBackend::InputCaptureState() const -> Result<UiInputCaptureState> {
    if (!impl_->initialized_) {
        return Result<UiInputCaptureState>::Err(ErrorCode::NotInitialized,
                                                "ImGuiBackend not initialized",
                                                duct::ErrorSubsystem::Editor);
    }
    return Result<UiInputCaptureState>::Ok(UiInputCaptureState{
        .wantCaptureMouse = impl_->input_.WantCaptureMouse(),
        .wantCaptureKeyboard = impl_->input_.WantCaptureKeyboard(),
        .wantTextInput = impl_->input_.WantTextInput(),
    });
}

auto ImGuiBackend::GetFontResolver() noexcept -> ui_theme::IUiFontResolver& {
    return impl_->fontRegistry_;
}

bool ImGuiBackend::IsMultiViewportRequired() const noexcept {
    return impl_->viewports_.IsRequired();
}

auto ImGuiBackend::QueryPlatformViewport(ImGuiPlatformViewportId viewport) const
    -> Result<ImGuiPlatformViewportInfo> {
    return impl_->viewports_.QueryPlatformViewport(viewport);
}

auto ImGuiBackend::ConfigureToolWindow(ImGuiPlatformViewportId viewport,
                                       const platform::WindowSizeConstraints& sizeConstraints)
    -> Result<platform::WindowChromeCapabilities> {
    return impl_->viewports_.ConfigureToolWindow(viewport, sizeConstraints);
}

auto ImGuiBackend::SubmitPlatformViewportHitTest(ImGuiPlatformViewportId viewport,
                                                 platform::WindowHitTestProvider provider)
    -> Result<void> {
    return impl_->viewports_.SubmitPlatformViewportHitTest(viewport, std::move(provider));
}

auto ImGuiBackend::MinimizePlatformViewport(ImGuiPlatformViewportId viewport) -> Result<void> {
    return impl_->viewports_.MinimizePlatformViewport(viewport);
}

auto ImGuiBackend::MaximizeOrRestorePlatformViewport(ImGuiPlatformViewportId viewport)
    -> Result<void> {
    return impl_->viewports_.MaximizeOrRestorePlatformViewport(viewport);
}

bool ImGuiBackend::OwnsSupplementalWindow(platform::WindowId window) const noexcept {
    return impl_->viewports_.OwnsSupplementalWindow(window);
}

auto ImGuiBackend::CollectSupplementalPresentationTargets() const
    -> Result<std::vector<rhi::PresentationTargetHandle>> {
    return impl_->viewports_.CollectPresentationTargets();
}

auto ImGuiBackend::ProcessSupplementalPresentationFrameReport(
    const SupplementalPresentationFrameReportView& report) -> Result<void> {
    auto processed = impl_->viewports_.ProcessFrameReport(report);
    if (processed.IsErr()) {
        return processed;
    }
    if (!report.submitted && impl_->finalizedFrame_.IsValid()) {
        impl_->finalizedFrame_ = {};
    }
    return Result<void>::Ok();
}

auto ImGuiBackend::TakeSupplementalPresentationFaults()
    -> Result<std::vector<SupplementalPresentationFault>> {
    return impl_->viewports_.TakeFaults();
}

auto ImGuiBackend::GetSupplementalPresentationDiagnostics() const
    -> Result<SupplementalPresentationDiagnostics> {
    return impl_->viewports_.GetDiagnostics();
}

auto ImGuiBackend::ServiceSupplementalPresentationRetirements(
    rhi::PresentationRetirementServiceMode mode) -> Result<void> {
    return impl_->viewports_.ServiceRetirements(mode);
}

auto detail::ImGuiBackendFaultInjectionAccess::ArmOneShot(ImGuiBackend& backend,
                                                          SupplementalPresentationFaultStage stage)
    -> Result<void> {
    return backend.impl_->viewports_.ArmFailureInjection(stage);
}

auto detail::ImGuiBackendFaultInjectionAccess::PendingOneShot(const ImGuiBackend& backend)
    -> Result<std::optional<SupplementalPresentationFaultStage>> {
    return backend.impl_->viewports_.PendingFailureInjection();
}

auto ImGuiBackend::BuildMultiViewportFrameGraph(
    frame_graph::FrameGraph& frameGraph,
    std::span<const rhi::AcquiredPresentationTarget> acquiredTargets,
    rhi::FrameResourceContext frameResource, std::uint64_t renderFrameSerial,
    UiBackendFinalizedFrameToken token, rhi::ClearColor clearColor,
    std::span<const frame_graph::ResourceHandle> sampledResources) -> Result<void> {
    if (!impl_->initialized_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "ImGuiBackend not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!impl_->viewports_.IsRequired()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "BuildMultiViewportFrameGraph requires Required policy",
                                 duct::ErrorSubsystem::Editor);
    }
    if (impl_->frameStarted_ || token != impl_->finalizedFrame_ ||
        impl_->preparedViewportBatch_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Multi-viewport frame token is stale or already prepared",
                                 duct::ErrorSubsystem::Editor);
    }
    if (frameResource.frameSerial == 0 || frameResource.framesInFlight == 0 ||
        frameResource.frameSlot >= frameResource.framesInFlight) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Multi-viewport frame resource context is invalid",
                                 duct::ErrorSubsystem::Editor);
    }
    if (renderFrameSerial == 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "BuildMultiViewportFrameGraph requires a non-zero render lifecycle serial",
            duct::ErrorSubsystem::Editor);
    }
    ImGui::SetCurrentContext(impl_->context_.Get());
    auto renderData = impl_->viewports_.CollectRenderData(acquiredTargets);
    if (renderData.IsErr()) {
        impl_->finalizedFrame_ = {};
        return Result<void>::Err(std::move(renderData).TakeError());
    }

    std::vector<ImGuiRhiRenderer::ViewportDrawData> drawViews;
    drawViews.reserve(renderData.Unwrap().size());
    for (const auto& viewport : renderData.Unwrap()) {
        drawViews.push_back(ImGuiRhiRenderer::ViewportDrawData{
            .drawData = viewport.drawData,
            .colorFormat = viewport.acquiredInfo.colorFormat,
        });
    }
    auto prepared =
        impl_->renderer_.PrepareBatch(drawViews, frameResource.frameSlot, renderFrameSerial);
    impl_->finalizedFrame_ = {};
    if (prepared.IsErr()) {
        return Result<void>::Err(std::move(prepared).TakeError());
    }
    impl_->preparedViewportBatch_ = prepared.Unwrap();

    auto finishPrepared = [this]() -> Result<void> {
        if (!impl_->preparedViewportBatch_.has_value()) {
            return Result<void>::Ok();
        }
        auto finished = impl_->renderer_.FinishPreparedBatch(*impl_->preparedViewportBatch_);
        impl_->preparedViewportBatch_.reset();
        return finished;
    };

    auto& builder = frameGraph.GetBuilder();
    for (std::size_t index = 0; index < renderData.Unwrap().size(); ++index) {
        const auto& viewport = renderData.Unwrap()[index];
        const std::string suffix = std::to_string(index);
        const std::string resourceName = "imgui.viewport.target." + suffix;
        auto imported = builder.ImportPresentationTarget(resourceName.c_str(), viewport.target,
                                                         viewport.acquiredInfo, frameResource);
        if (imported.IsErr()) {
            auto failure = std::move(imported).TakeError();
            auto cleanup = finishPrepared();
            if (cleanup.IsErr()) {
                failure = std::move(failure).WithRelated(std::move(cleanup).TakeError());
            }
            return Result<void>::Err(std::move(failure));
        }
        const auto backbuffer = imported.Unwrap();
        const auto acquiredInfo = viewport.acquiredInfo;
        const auto viewportClearColor =
            viewport.transparentFramebuffer ? rhi::ClearColor{0.0F, 0.0F, 0.0F, 0.0F} : clearColor;
        const auto batchToken = prepared.Unwrap();
        const bool lastViewport = index + 1 == renderData.Unwrap().size();
        const std::string passName = "imgui.viewport.render." + suffix;
        auto pass = builder.BeginPass(
            passName, frame_graph::PassType::Graphics,
            [this, backbuffer, acquiredInfo, batchToken, index, lastViewport,
             viewportClearColor](frame_graph::ExecuteContext& context) -> Result<void> {
                auto failAndFinish = [this](Error failure) -> Result<void> {
                    if (impl_->preparedViewportBatch_.has_value()) {
                        auto cleanup =
                            impl_->renderer_.FinishPreparedBatch(*impl_->preparedViewportBatch_);
                        impl_->preparedViewportBatch_.reset();
                        if (cleanup.IsErr()) {
                            failure =
                                std::move(failure).WithRelated(std::move(cleanup).TakeError());
                        }
                    }
                    return Result<void>::Err(std::move(failure));
                };

                auto target = context.ResolvePresentationTarget(
                    backbuffer, frame_graph::FrameAccessIntent::Write);
                if (target.IsErr()) {
                    return failAndFinish(std::move(target).TakeError());
                }
                rhi::RenderingInfo rendering{};
                rendering.colorAttachment.target.kind =
                    rhi::RenderingAttachmentTargetKind::PresentationTarget;
                rendering.colorAttachment.target.presentationTarget = target.Unwrap();
                rendering.colorAttachment.format = acquiredInfo.colorFormat;
                rendering.colorAttachment.clearColor = viewportClearColor;
                rendering.colorAttachment.loadOp = rhi::LoadOp::Clear;
                rendering.colorAttachment.storeOp = rhi::StoreOp::Store;
                rendering.colorAttachment.finalState = rhi::ResourceState::Present;
                rendering.renderWidth = acquiredInfo.width;
                rendering.renderHeight = acquiredInfo.height;
                rendering.transitionPolicy = rhi::RenderingTransitionPolicy::External;

                auto begin = context.commandList.BeginRendering(rendering);
                if (begin.IsErr()) {
                    return failAndFinish(std::move(begin).TakeError());
                }
                auto rendered =
                    impl_->renderer_.RenderPreparedViewport(context.commandList, batchToken, index);
                if (rendered.IsErr()) {
                    Error failure = std::move(rendered).TakeError();
                    auto end = context.commandList.EndRendering();
                    if (end.IsErr()) {
                        failure = std::move(failure).WithRelated(std::move(end).TakeError());
                    }
                    return failAndFinish(std::move(failure));
                }
                auto end = context.commandList.EndRendering();
                if (end.IsErr()) {
                    return failAndFinish(std::move(end).TakeError());
                }
                if (lastViewport) {
                    auto finished = impl_->renderer_.FinishPreparedBatch(batchToken);
                    impl_->preparedViewportBatch_.reset();
                    return finished;
                }
                return Result<void>::Ok();
            });
        if (pass.IsErr()) {
            auto failure = std::move(pass).TakeError();
            auto cleanup = finishPrepared();
            if (cleanup.IsErr()) {
                failure = std::move(failure).WithRelated(std::move(cleanup).TakeError());
            }
            return Result<void>::Err(std::move(failure));
        }
        for (const auto resource : sampledResources) {
            if (resource == frame_graph::kInvalidResourceHandle) {
                auto failure =
                    Error(ErrorCode::InvalidData, "Multi-viewport UI sampled resource is invalid",
                          ErrorSubsystem::Editor);
                auto cleanup = finishPrepared();
                if (cleanup.IsErr()) {
                    failure = std::move(failure).WithRelated(std::move(cleanup).TakeError());
                }
                return Result<void>::Err(std::move(failure));
            }
            auto read = builder.Read(resource, rhi::ResourceState::ShaderRead,
                                     frame_graph::FrameAccessStage::FragmentShader,
                                     frame_graph::FrameQueueIntent::Graphics);
            if (read.IsErr()) {
                auto failure = std::move(read).TakeError();
                auto cleanup = finishPrepared();
                if (cleanup.IsErr()) {
                    failure = std::move(failure).WithRelated(std::move(cleanup).TakeError());
                }
                return Result<void>::Err(std::move(failure));
            }
        }
        auto attachment =
            builder.SetColorAttachment(backbuffer, rhi::LoadOp::Clear, rhi::StoreOp::Store);
        if (attachment.IsErr()) {
            auto failure = std::move(attachment).TakeError();
            auto cleanup = finishPrepared();
            if (cleanup.IsErr()) {
                failure = std::move(failure).WithRelated(std::move(cleanup).TakeError());
            }
            return Result<void>::Err(std::move(failure));
        }
    }
    return Result<void>::Ok();
}

} // namespace duct::imgui_backend
