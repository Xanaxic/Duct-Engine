#include "imgui_backend.h"

#include "imgui_context.h"
#include "imgui_font_atlas.h"
#include "imgui_font_registry.h"
#include "imgui_platform_input.h"
#include "imgui_rhi_renderer.h"
#include "imgui_texture_asset.h"
#include "imgui_texture_registry.h"

#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/platform/event.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <imgui.h>

#include <exception>
#include <memory>
#include <string>

namespace duct::imgui_backend {

struct ImGuiBackend::Impl {
    bool initialized_ = false;
    bool frameStarted_ = false;
    ImGuiContextOwner context_{};
    ImGuiPlatformInput input_{};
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
    auto inputResult = impl_->input_.Initialize(impl_->context_.Get());
    if (inputResult.IsErr()) {
        impl_->context_.Destroy();
        return inputResult;
    }

    // 3. Optional asset-backed fonts. Backend-only tests may omit this and keep
    // ImGui's default atlas behavior; product/lab paths must provide real fonts.
    if (!desc.fontAssets.empty()) {
        auto fontResult =
            impl_->fontRegistry_.AddFontAssets(impl_->context_.Get(), desc.fontAssets);
        if (fontResult.IsErr()) {
            impl_->fontRegistry_.Clear();
            impl_->input_.Shutdown();
            impl_->context_.Destroy();
            return fontResult;
        }
    }

    // 4. Texture registry (bind group layout + per-frame bind groups).
    //    The registry validates zero and overflow.
    auto registryResult = impl_->registry_.Initialize(*desc.device, desc.framesInFlight,
                                                      desc.textureBudget.maxTextures);
    if (registryResult.IsErr()) {
        impl_->fontRegistry_.Clear();
        impl_->input_.Shutdown();
        impl_->context_.Destroy();
        return registryResult;
    }

    // 5. Font atlas upload (builds io.Fonts and creates texture+sampler).
    auto atlasResult = impl_->fontAtlas_.Build(*desc.device, impl_->context_.Get());
    if (atlasResult.IsErr()) {
        impl_->registry_.Shutdown();
        impl_->fontRegistry_.Clear();
        impl_->input_.Shutdown();
        impl_->context_.Destroy();
        return atlasResult;
    }

    // 6. Register the font atlas as the first Duct texture handle and bind it internally.
    auto fontIdResult =
        impl_->registry_.Register(impl_->fontAtlas_.GetTexture(), impl_->fontAtlas_.GetSampler());
    if (fontIdResult.IsErr()) {
        impl_->fontAtlas_.Shutdown();
        impl_->registry_.Shutdown();
        impl_->fontRegistry_.Clear();
        impl_->input_.Shutdown();
        impl_->context_.Destroy();
        return Result<void>::Err(std::move(fontIdResult).TakeError());
    }
    impl_->fontTextureId_ = fontIdResult.Unwrap();

    ImGui::SetCurrentContext(impl_->context_.Get());
    ImGui::GetIO().Fonts->SetTexID(static_cast<ImTextureID>(impl_->fontTextureId_.Pack()));

    // 7. Optional ordered editor icon atlases upload/register. Product/editor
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
            impl_->input_.Shutdown();
            impl_->context_.Destroy();
            return Result<void>::Err(std::move(iconIdResult).TakeError());
        }
        impl_->iconAtlasTextureIds_.push_back(iconIdResult.Unwrap());
        impl_->iconAtlases_.push_back(std::move(atlas));
    }

    // 8. Renderer (pipeline + per-frame buffers).
    auto rendererResult = impl_->renderer_.Initialize(
        *desc.device, impl_->registry_, desc.shaderDir, desc.colorFormat, desc.framesInFlight);
    if (rendererResult.IsErr()) {
        ShutdownTextureAssets(impl_->iconAtlases_);
        impl_->iconAtlasTextureIds_.clear();
        impl_->fontAtlas_.Shutdown();
        impl_->registry_.Shutdown();
        impl_->fontRegistry_.Clear();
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
    impl_->initialized_ = false;
}

auto ImGuiBackend::ProcessEvent(const platform::Event& event) -> Result<void> {
    if (!impl_->initialized_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "ImGuiBackend not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    ImGui::SetCurrentContext(impl_->context_.Get());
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

    auto metrics = impl_->input_.NewFrame(window, deltaSeconds);
    if (metrics.IsErr()) {
        return Result<ui_runtime::UiHostFrameToken>::Err(std::move(metrics).TakeError());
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

    auto cursorResult = impl_->input_.UpdateMouseCursor(window);
    ImGui::Render();
    impl_->frameStarted_ = false;

    // Reconcile IME after the frame so io.WantTextInput reflects this frame's widgets.
    auto imeResult = impl_->input_.UpdateImeState(window);
    if (cursorResult.IsErr()) {
        if (imeResult.IsErr()) {
            const std::string imeMessage{imeResult.GetError().Message()};
            DUCT_LOG_WARN(kLogCategory, "ImGuiBackend::EndFrame also failed to update IME: %s",
                          imeMessage.c_str());
        }
        impl_->activeFrame_ = ui_runtime::UiHostFrameToken{};
        impl_->finalizedFrame_ = UiBackendFinalizedFrameToken{};
        return Result<UiBackendFinalizedFrameToken>::Err(std::move(cursorResult).TakeError());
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
    impl_->frameStarted_ = false;
    impl_->activeFrame_ = ui_runtime::UiHostFrameToken{};
    impl_->finalizedFrame_ = UiBackendFinalizedFrameToken{};
    return Result<void>::Ok();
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

} // namespace duct::imgui_backend
