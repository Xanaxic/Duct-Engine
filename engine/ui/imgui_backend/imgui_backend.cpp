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
#include "imgui_viewport_pointer_state_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/platform/event.h"
#include "engine/platform/window.h"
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
    ui_runtime::HostFrameToken activeFrame_{};
    FinalizedFrameToken finalizedFrame_{};
    std::optional<ImGuiRhiRenderer::PreparedBatchToken> preparedViewportBatch_{};
};

namespace {
constexpr log::Category kLogCategory{"ImGuiBackend"};

[[nodiscard]] auto LoadAndRegisterTexture(rhi::Device& device, ImGuiTextureRegistry& registry,
                                          ImGuiTextureAsset& asset, const std::string& path,
                                          const std::string& debugName, rhi::Format format)
    -> Result<UiTextureHandle> {
    DUCT_TRY(asset.LoadPngRgba8(device, path, debugName, format));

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
    impl_->activeFrame_ = ui_runtime::HostFrameToken{};
    impl_->finalizedFrame_ = FinalizedFrameToken{};
    impl_->preparedViewportBatch_.reset();
    impl_->initialized_ = false;
}

auto ImGuiBackend::ProcessEvent(const platform::Event& event) -> Result<void> {
    if (!impl_->initialized_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "ImGuiBackend not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    ImGui::SetCurrentContext(impl_->context_.Get());
    using ET = platform::EventType;
    DUCT_TRY(impl_->viewports_.ProcessPointerEvent(event));
    if (event.type == ET::Quit)
        DUCT_TRY(CancelInput());
    else if (event.type == ET::WindowClose || event.type == ET::WindowMinimized)
        DUCT_TRY(CancelInput(event.windowId));
    switch (event.type) {
    case ET::MouseMove:
    case ET::MouseButtonDown:
    case ET::MouseButtonUp:
    case ET::MouseWheel:
    case ET::KeyDown:
    case ET::KeyUp:
    case ET::TextInput:
    case ET::WindowFocus:
        impl_->input_.QueueEvent(event);
        return Result<void>::Ok();
    default:
        break;
    }
    auto viewportResult = impl_->viewports_.ProcessEvent(event);
    if (viewportResult.IsErr()) {
        return viewportResult;
    }
    return impl_->input_.ProcessEvent(event);
}

auto detail::ImGuiViewportPointerStateAccess::HasPointerInput(const ImGuiBackend& backend) -> bool {
    return HasPointerInput(backend.impl_->viewports_);
}

auto ImGuiBackend::CancelInput(std::optional<platform::WindowId> window) -> Result<void> {
    if (!impl_->initialized_)
        return Result<void>::Err(ErrorCode::NotInitialized, "ImGuiBackend not initialized",
                                 ErrorSubsystem::Editor);
    ImGui::SetCurrentContext(impl_->context_.Get());
    impl_->input_.CancelInput(window);
    return impl_->viewports_.CancelPointerInput(window);
}

auto ImGuiBackend::ProcessedInputEvents() const noexcept -> std::span<const InputEvent> {
    return impl_->input_.ProcessedEvents();
}

auto ImGuiBackend::BeginFrame(platform::Window& window, float deltaSeconds,
                              const InputEventHandler& inputHandler)
    -> Result<ui_runtime::HostFrameToken> {
    if (!impl_->initialized_) {
        return Result<ui_runtime::HostFrameToken>::Err(ErrorCode::NotInitialized,
                                                       "ImGuiBackend not initialized",
                                                       duct::ErrorSubsystem::Editor);
    }
    if (impl_->frameStarted_ || impl_->activeFrame_.IsValid() || impl_->finalizedFrame_.IsValid()) {
        return Result<ui_runtime::HostFrameToken>::Err(
            ErrorCode::InvalidState, "ImGuiBackend::BeginFrame called while a frame is active",
            duct::ErrorSubsystem::Editor);
    }
    ImGui::SetCurrentContext(impl_->context_.Get());
    impl_->renderer_.CollectDeferredBuffersAtSafePoint();

    auto prepareInput = [&]() -> Result<bool> {
        const auto inputBatch = impl_->input_.TakeInputBatch();
        DUCT_TRY_ASSIGN(const bool primaryFocused, window.IsFocused());
        for (std::size_t i = 0; i < inputBatch.size(); ++i) {
            auto source = inputBatch[i];
            source.popupOpen = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup);
            source.primaryWindowFocused = primaryFocused;
            if (source.event.type == platform::EventType::WindowFocus) {
                source.applicationFocused = source.event.data.windowFocus.gained;
                if (impl_->viewports_.IsRequired()) {
                    DUCT_TRY_ASSIGN(source.applicationFocused,
                                    impl_->viewports_.HasFocusedWindow());
                }
                // Resolve focus after the platform event pump, at the ordered focus
                // boundary. A transient loss during an internal handoff is not app loss.
                if (!source.applicationFocused) {
                    DUCT_TRY(CancelInput());
                }
            }
            InputDelivery delivery = InputDelivery::Native;
            if (inputHandler) {
                DUCT_TRY_ASSIGN(delivery, inputHandler(source));
            }
            if (delivery == InputDelivery::Deferred) {
                impl_->input_.DeferInputBatch(std::span{inputBatch}.subspan(i));
                break;
            }
            if (delivery == InputDelivery::Native)
                DUCT_TRY(impl_->viewports_.ProcessEvent(source.event));
            DUCT_TRY(impl_->input_.SubmitEvent(source, delivery));
        }
        DUCT_TRY(impl_->input_.NewFrame(window, deltaSeconds));
        // Cursor maintenance runs every frame; only live coordinates wait for ordered input.
        return impl_->viewports_.UpdatePointerState(
            impl_->input_, window, inputBatch.empty() && !impl_->input_.HasPendingEvents());
    };
    auto prepared = prepareInput();
    if (prepared.IsErr()) {
        // No frame token exists yet. Discard partial delivery here so recovery cannot replay it.
        auto error = std::move(prepared).TakeError();
        auto cancelled = CancelInput();
        if (cancelled.IsErr())
            error = std::move(error).WithRelated(std::move(cancelled).TakeError());
        return Result<ui_runtime::HostFrameToken>::Err(std::move(error));
    }
    impl_->context_.BeginFrame(prepared.Unwrap());
    impl_->input_.CollectProcessedEvents();
    impl_->frameStarted_ = true;
    if (impl_->nextFrameSerial_ == 0) {
        impl_->nextFrameSerial_ = 1;
    }
    impl_->activeFrame_ = ui_runtime::HostFrameToken{impl_->nextFrameSerial_++};
    return Result<ui_runtime::HostFrameToken>::Ok(impl_->activeFrame_);
}

auto ImGuiBackend::EndFrame(platform::Window& window, ui_runtime::HostFrameToken token,
                            bool suppressNativeTextInput) -> Result<FinalizedFrameToken> {
    if (!impl_->initialized_) {
        return Result<FinalizedFrameToken>::Err(ErrorCode::NotInitialized,
                                                "ImGuiBackend not initialized",
                                                duct::ErrorSubsystem::Editor);
    }
    if (!impl_->frameStarted_ || token != impl_->activeFrame_) {
        return Result<FinalizedFrameToken>::Err(
            ErrorCode::InvalidState, "ImGuiBackend::EndFrame token does not match active frame",
            duct::ErrorSubsystem::Editor);
    }
    ImGui::SetCurrentContext(impl_->context_.Get());

    ImGui::Render();
    impl_->input_.CaptureKeyboardClaims();
    impl_->frameStarted_ = false;

    // UpdatePlatformWindows owns creation/update only. Duct's frame transaction
    // remains the sole renderer/presenter for every viewport.
    auto viewportResult = impl_->viewports_.UpdateAfterRender();
    // Reconcile IME after Render so the callback has this frame's focused viewport.
    auto imeResult = impl_->viewports_.IsRequired()
                         ? impl_->viewports_.UpdateImeState(window, suppressNativeTextInput)
                         : impl_->input_.UpdateImeState(window, suppressNativeTextInput);
    if (viewportResult.IsErr() || imeResult.IsErr()) {
        const bool viewportFailed = viewportResult.IsErr();
        auto error = viewportFailed ? std::move(viewportResult).TakeError()
                                    : std::move(imeResult).TakeError();
        if (viewportFailed && imeResult.IsErr())
            error = std::move(error).WithRelated(std::move(imeResult).TakeError());
        auto cancelled = CancelInput();
        if (cancelled.IsErr())
            error = std::move(error).WithRelated(std::move(cancelled).TakeError());
        impl_->activeFrame_ = ui_runtime::HostFrameToken{};
        impl_->finalizedFrame_ = FinalizedFrameToken{};
        return Result<FinalizedFrameToken>::Err(std::move(error));
    }
    impl_->activeFrame_ = ui_runtime::HostFrameToken{};
    impl_->finalizedFrame_ = FinalizedFrameToken{token.Serial()};
    return Result<FinalizedFrameToken>::Ok(impl_->finalizedFrame_);
}

auto ImGuiBackend::AbortFrame(ui_runtime::HostFrameToken token) -> Result<void> {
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
    auto cancelled = CancelInput();
    ImGui::EndFrame();
    auto viewportResult = impl_->viewports_.UpdateAfterRender();
    impl_->frameStarted_ = false;
    impl_->activeFrame_ = ui_runtime::HostFrameToken{};
    impl_->finalizedFrame_ = FinalizedFrameToken{};
    if (cancelled.IsErr()) {
        if (viewportResult.IsErr())
            return Result<void>::Err(std::move(cancelled).TakeError().WithRelated(
                std::move(viewportResult).TakeError()));
        return cancelled;
    }
    return viewportResult;
}

auto ImGuiBackend::DiscardFinalizedFrame(FinalizedFrameToken token) -> Result<void> {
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
    ImGui::SetCurrentContext(impl_->context_.Get());
    auto cancelled = CancelInput();
    impl_->finalizedFrame_ = FinalizedFrameToken{};
    return cancelled;
}

auto ImGuiBackend::Render(rhi::CommandList& commandList, std::uint32_t frameSlot,
                          FinalizedFrameToken token, std::uint64_t renderFrameSerial)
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
    impl_->finalizedFrame_ = FinalizedFrameToken{};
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

auto ImGuiBackend::GetIconAtlasInfos() const -> Result<std::vector<IconAtlasInfo>> {
    if (!impl_->initialized_) {
        return Result<std::vector<IconAtlasInfo>>::Err(ErrorCode::NotInitialized,
                                                       "ImGuiBackend not initialized",
                                                       duct::ErrorSubsystem::Editor);
    }
    if (impl_->iconAtlases_.empty() ||
        impl_->iconAtlases_.size() != impl_->iconAtlasTextureIds_.size()) {
        return Result<std::vector<IconAtlasInfo>>::Err(ErrorCode::InvalidData,
                                                       "ImGuiBackend icon atlases are not loaded",
                                                       duct::ErrorSubsystem::Editor);
    }

    std::vector<IconAtlasInfo> infos;
    infos.reserve(impl_->iconAtlases_.size());
    for (std::size_t i = 0; i < impl_->iconAtlases_.size(); ++i) {
        infos.push_back(IconAtlasInfo{
            .texture = impl_->iconAtlasTextureIds_[i],
            .width = impl_->iconAtlases_[i]->GetWidth(),
            .height = impl_->iconAtlases_[i]->GetHeight(),
        });
    }
    return Result<std::vector<IconAtlasInfo>>::Ok(std::move(infos));
}

auto ImGuiBackend::InputCaptureState() const -> Result<imgui_backend::InputCaptureState> {
    if (!impl_->initialized_) {
        return Result<imgui_backend::InputCaptureState>::Err(ErrorCode::NotInitialized,
                                                             "ImGuiBackend not initialized",
                                                             duct::ErrorSubsystem::Editor);
    }
    return Result<imgui_backend::InputCaptureState>::Ok(imgui_backend::InputCaptureState{
        .wantCaptureMouse = impl_->input_.WantCaptureMouse(),
        .wantCaptureKeyboard = impl_->input_.WantCaptureKeyboard(),
        .wantTextInput = impl_->input_.WantTextInput(),
    });
}

auto ImGuiBackend::GetFontResolver() noexcept -> ui_theme::IFontResolver& {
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

auto ImGuiBackend::SubmitHitTestProvider(ImGuiPlatformViewportId viewport,
                                         platform::WindowHitTestProvider provider) -> Result<void> {
    return impl_->viewports_.SubmitHitTestProvider(viewport, std::move(provider));
}

auto ImGuiBackend::Minimize(ImGuiPlatformViewportId viewport) -> Result<void> {
    return impl_->viewports_.Minimize(viewport);
}

auto ImGuiBackend::ToggleMaximize(ImGuiPlatformViewportId viewport) -> Result<void> {
    return impl_->viewports_.ToggleMaximize(viewport);
}

auto ImGuiBackend::SetRelativePointerMode(platform::WindowId window,
                                          platform::WindowRelativePointerMode mode)
    -> Result<void> {
    return impl_->viewports_.SetRelativePointerMode(window, mode);
}

bool ImGuiBackend::OwnsSupplementalWindow(platform::WindowId window) const noexcept {
    return impl_->viewports_.OwnsSupplementalWindow(window);
}

auto ImGuiBackend::CollectSupplementalTargets() const
    -> Result<std::vector<rhi::PresentationTargetHandle>> {
    return impl_->viewports_.CollectPresentationTargets();
}

auto ImGuiBackend::ProcessSupplementalFrameReport(const SupplementalFrameReportView& report)
    -> Result<void> {
    auto processed = impl_->viewports_.ProcessFrameReport(report);
    if (processed.IsErr()) {
        return processed;
    }
    if (!report.submitted && impl_->finalizedFrame_.IsValid()) {
        impl_->finalizedFrame_ = {};
    }
    return Result<void>::Ok();
}

auto ImGuiBackend::TakeSupplementalFaults() -> Result<std::vector<SupplementalFault>> {
    return impl_->viewports_.TakeFaults();
}

auto ImGuiBackend::GetSupplementalDiagnostics() const -> Result<SupplementalDiagnostics> {
    return impl_->viewports_.GetDiagnostics();
}

auto ImGuiBackend::ServiceSupplementalRetirements(rhi::PresentationRetirementServiceMode mode)
    -> Result<void> {
    return impl_->viewports_.ServiceRetirements(mode);
}

auto detail::ImGuiBackendFaultInjectionAccess::ArmOneShot(ImGuiBackend& backend,
                                                          SupplementalFaultStage stage)
    -> Result<void> {
    return backend.impl_->viewports_.ArmFailureInjection(stage);
}

auto detail::ImGuiBackendFaultInjectionAccess::PendingOneShot(const ImGuiBackend& backend)
    -> Result<std::optional<SupplementalFaultStage>> {
    return backend.impl_->viewports_.PendingFailureInjection();
}

auto ImGuiBackend::BuildMultiViewportFrameGraph(
    frame_graph::Graph& frameGraph,
    std::span<const rhi::AcquiredPresentationTarget> acquiredTargets,
    rhi::FrameResourceContext frameResource, std::uint64_t renderFrameSerial,
    FinalizedFrameToken token, rhi::ClearColor clearColor,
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
            },
            {.owner = profiler::Owner::Editor, .displayName = "Editor UI"});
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
