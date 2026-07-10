#include "imgui_backend.h"

#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/platform/event.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <imgui.h>

#include <memory>
#include <string>

namespace duct::imgui_backend {

namespace {
constexpr log::Category kLogCategory{"ImGuiBackend"};

[[nodiscard]] auto LoadAndRegisterTexture(rhi::RHIDevice& device, ImGuiTextureRegistry& registry,
                                          ImGuiTextureAsset& asset, const std::string& path,
                                          const std::string& debugName, rhi::Format format)
    -> Result<UiTextureId> {
    auto loadResult = asset.LoadPngRgba8(device, path, debugName, format);
    if (loadResult.IsErr()) {
        return Result<UiTextureId>::Err(loadResult.GetError(),
                                        std::string(loadResult.GetMessage()));
    }

    auto idResult = registry.Register(asset.GetTexture(), asset.GetSampler());
    if (idResult.IsErr()) {
        asset.Shutdown();
        return Result<UiTextureId>::Err(idResult.GetError(), std::string(idResult.GetMessage()));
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

ImGuiBackend::~ImGuiBackend() {
    Shutdown();
}

auto ImGuiBackend::Initialize(const ImGuiBackendDesc& desc) -> Result<void> {
    if (initialized_) {
        return Result<void>::Err(ErrorCode::InvalidData, "ImGuiBackend already initialized");
    }
    if (desc.device == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "ImGuiBackendDesc.device is null");
    }
    if (desc.framesInFlight == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ImGuiBackendDesc.framesInFlight must be >= 1");
    }
    if (desc.colorFormat == rhi::Format::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ImGuiBackendDesc.colorFormat is Undefined");
    }

    // 1. Context (must exist before any ImGui:: calls).
    auto ctxResult = context_.Create();
    if (ctxResult.IsErr()) {
        return ctxResult;
    }

    // 2. Platform input bridge (sets backend platform flags on the IO).
    auto inputResult = input_.Initialize(context_.Get());
    if (inputResult.IsErr()) {
        context_.Destroy();
        return inputResult;
    }

    // 3. Optional asset-backed fonts. Backend-only tests may omit this and keep
    // ImGui's default atlas behavior; product/lab paths must provide real fonts.
    if (!desc.fontAssets.empty()) {
        auto fontResult = fontRegistry_.AddFontAssets(context_.Get(), desc.fontAssets);
        if (fontResult.IsErr()) {
            fontRegistry_.Clear();
            input_.Shutdown();
            context_.Destroy();
            return fontResult;
        }
    }

    // 4. Texture registry (bind group layout + per-frame bind groups).
    //    The default descriptor keeps the E7 budget of font + viewport + icon atlas;
    //    callers that need DGUI effect/thumbnail textures must request a larger
    //    explicit fixed budget.  The registry validates zero and overflow.
    auto registryResult =
        registry_.Initialize(*desc.device, desc.framesInFlight, desc.textureBudget.maxTextures);
    if (registryResult.IsErr()) {
        fontRegistry_.Clear();
        input_.Shutdown();
        context_.Destroy();
        return registryResult;
    }

    // 5. Font atlas upload (builds io.Fonts and creates texture+sampler).
    auto atlasResult = fontAtlas_.Build(*desc.device, context_.Get());
    if (atlasResult.IsErr()) {
        registry_.Shutdown();
        fontRegistry_.Clear();
        input_.Shutdown();
        context_.Destroy();
        return atlasResult;
    }

    // 6. Register the font atlas as the first UiTextureId and bind it into ImGui.
    auto fontIdResult = registry_.Register(fontAtlas_.GetTexture(), fontAtlas_.GetSampler());
    if (fontIdResult.IsErr()) {
        fontAtlas_.Shutdown();
        registry_.Shutdown();
        fontRegistry_.Clear();
        input_.Shutdown();
        context_.Destroy();
        return Result<void>::Err(fontIdResult.GetError(), std::string(fontIdResult.GetMessage()));
    }
    fontTextureId_ = fontIdResult.Unwrap();

    ImGui::SetCurrentContext(context_.Get());
    ImGui::GetIO().Fonts->SetTexID(static_cast<ImTextureID>(fontTextureId_.Pack()));

    // 7. Optional ordered editor icon atlases upload/register. Product/editor
    // runtime requires these descriptors; backend-only tests may omit them.
    iconAtlases_.reserve(desc.iconAtlasPaths.size());
    iconAtlasTextureIds_.reserve(desc.iconAtlasPaths.size());
    for (std::size_t i = 0; i < desc.iconAtlasPaths.size(); ++i) {
        auto atlas = std::make_unique<ImGuiTextureAsset>();
        const std::string debugName = "DuctEditorIconAtlas" + std::to_string(i);
        auto iconIdResult =
            LoadAndRegisterTexture(*desc.device, registry_, *atlas, desc.iconAtlasPaths[i],
                                   debugName, rhi::Format::R8G8B8A8_SRGB);
        if (iconIdResult.IsErr()) {
            ShutdownTextureAssets(iconAtlases_);
            iconAtlasTextureIds_.clear();
            fontAtlas_.Shutdown();
            registry_.Shutdown();
            fontRegistry_.Clear();
            input_.Shutdown();
            context_.Destroy();
            return Result<void>::Err(iconIdResult.GetError(),
                                     std::string(iconIdResult.GetMessage()));
        }
        iconAtlasTextureIds_.push_back(iconIdResult.Unwrap());
        iconAtlases_.push_back(std::move(atlas));
    }

    // 8. Optional DGUI Product-tier effect atlases. They are permanent UI
    // textures registered at backend initialization, never uploaded per frame.
    if (!desc.noiseAtlasPath.empty()) {
        auto noiseIdResult =
            LoadAndRegisterTexture(*desc.device, registry_, noiseAtlas_, desc.noiseAtlasPath,
                                   "DuctDguiNoiseAtlas", rhi::Format::R8G8B8A8_UNorm);
        if (noiseIdResult.IsErr()) {
            ShutdownTextureAssets(iconAtlases_);
            iconAtlasTextureIds_.clear();
            fontAtlas_.Shutdown();
            registry_.Shutdown();
            fontRegistry_.Clear();
            input_.Shutdown();
            context_.Destroy();
            return Result<void>::Err(noiseIdResult.GetError(),
                                     std::string(noiseIdResult.GetMessage()));
        }
        noiseAtlasTextureId_ = noiseIdResult.Unwrap();
    }
    if (!desc.shadowAtlasPath.empty()) {
        auto shadowIdResult =
            LoadAndRegisterTexture(*desc.device, registry_, shadowAtlas_, desc.shadowAtlasPath,
                                   "DuctDguiShadowAtlas", rhi::Format::R8G8B8A8_UNorm);
        if (shadowIdResult.IsErr()) {
            noiseAtlas_.Shutdown();
            ShutdownTextureAssets(iconAtlases_);
            iconAtlasTextureIds_.clear();
            fontAtlas_.Shutdown();
            registry_.Shutdown();
            fontRegistry_.Clear();
            input_.Shutdown();
            context_.Destroy();
            return Result<void>::Err(shadowIdResult.GetError(),
                                     std::string(shadowIdResult.GetMessage()));
        }
        shadowAtlasTextureId_ = shadowIdResult.Unwrap();
    }

    // 9. Renderer (pipeline + per-frame buffers).
    auto rendererResult = renderer_.Initialize(*desc.device, registry_, desc.shaderDir,
                                               desc.colorFormat, desc.framesInFlight);
    if (rendererResult.IsErr()) {
        shadowAtlas_.Shutdown();
        noiseAtlas_.Shutdown();
        ShutdownTextureAssets(iconAtlases_);
        iconAtlasTextureIds_.clear();
        fontAtlas_.Shutdown();
        registry_.Shutdown();
        fontRegistry_.Clear();
        input_.Shutdown();
        context_.Destroy();
        return rendererResult;
    }

    initialized_ = true;
    DUCT_LOG_INFO(kLogCategory, "ImGui backend initialized (font UiTextureId index=%u)",
                  fontTextureId_.index);
    return Result<void>::Ok();
}

void ImGuiBackend::Shutdown() noexcept {
    if (!initialized_) {
        return;
    }
    // Reverse construction order; context destroyed last so IO is valid during
    // the platform-input teardown.  Make our context current first: input_.Shutdown()
    // touches ImGui::GetIO(), which must resolve to this backend's context rather
    // than whatever was last set globally (matters for multi-context / tests).
    ImGui::SetCurrentContext(context_.Get());
    renderer_.Shutdown();
    shadowAtlas_.Shutdown();
    noiseAtlas_.Shutdown();
    ShutdownTextureAssets(iconAtlases_);
    fontAtlas_.Shutdown();
    registry_.Shutdown();
    fontRegistry_.Clear();
    input_.Shutdown();
    context_.Destroy();
    iconAtlasTextureIds_.clear();
    noiseAtlasTextureId_ = UiTextureId{};
    shadowAtlasTextureId_ = UiTextureId{};
    fontTextureId_ = UiTextureId{};
    frameStarted_ = false;
    initialized_ = false;
}

auto ImGuiBackend::ProcessEvent(const platform::Event& event) -> Result<void> {
    if (!initialized_) {
        return Result<void>::Err(ErrorCode::InvalidData, "ImGuiBackend not initialized");
    }
    ImGui::SetCurrentContext(context_.Get());
    return input_.ProcessEvent(event);
}

auto ImGuiBackend::BeginFrame(platform::Window& window, float deltaSeconds) -> Result<void> {
    if (!initialized_) {
        return Result<void>::Err(ErrorCode::InvalidData, "ImGuiBackend not initialized");
    }
    if (frameStarted_) {
        return Result<void>::Err(ErrorCode::InvalidData, "ImGuiBackend::BeginFrame called twice");
    }
    ImGui::SetCurrentContext(context_.Get());

    auto metrics = input_.NewFrame(window, deltaSeconds);
    if (metrics.IsErr()) {
        return metrics;
    }
    ImGui::NewFrame();
    frameStarted_ = true;
    return Result<void>::Ok();
}

auto ImGuiBackend::EndFrame(platform::Window& window) -> Result<void> {
    if (!initialized_) {
        return Result<void>::Err(ErrorCode::InvalidData, "ImGuiBackend not initialized");
    }
    if (!frameStarted_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ImGuiBackend::EndFrame without BeginFrame");
    }
    ImGui::SetCurrentContext(context_.Get());

    auto cursorResult = input_.UpdateMouseCursor(window);
    ImGui::Render();
    frameStarted_ = false;

    // Reconcile IME after the frame so io.WantTextInput reflects this frame's widgets.
    auto imeResult = input_.UpdateImeState(window);
    if (cursorResult.IsErr()) {
        if (imeResult.IsErr()) {
            const std::string imeMessage{imeResult.GetMessage()};
            DUCT_LOG_WARN(kLogCategory, "ImGuiBackend::EndFrame also failed to update IME: %s",
                          imeMessage.c_str());
        }
        return cursorResult;
    }
    return imeResult;
}

auto ImGuiBackend::Render(rhi::RHICommandList& commandList, std::uint32_t frameSlot)
    -> Result<void> {
    if (!initialized_) {
        return Result<void>::Err(ErrorCode::InvalidData, "ImGuiBackend not initialized");
    }
    if (frameStarted_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ImGuiBackend::Render called before EndFrame");
    }
    ImGui::SetCurrentContext(context_.Get());
    return renderer_.Render(commandList, ImGui::GetDrawData(), frameSlot);
}

auto ImGuiBackend::RegisterTexture(rhi::TextureHandle texture, rhi::SamplerHandle sampler)
    -> Result<UiTextureId> {
    if (!initialized_) {
        return Result<UiTextureId>::Err(ErrorCode::InvalidData, "ImGuiBackend not initialized");
    }
    return registry_.Register(texture, sampler);
}

auto ImGuiBackend::UpdateTexture(UiTextureId id, rhi::TextureHandle texture,
                                 rhi::SamplerHandle sampler, std::uint32_t currentFrameSlot)
    -> Result<void> {
    if (!initialized_) {
        return Result<void>::Err(ErrorCode::InvalidData, "ImGuiBackend not initialized");
    }
    return registry_.Update(id, texture, sampler, currentFrameSlot);
}

auto ImGuiBackend::GetIconAtlasInfos() const -> Result<std::vector<ImGuiIconAtlasInfo>> {
    if (!initialized_) {
        return Result<std::vector<ImGuiIconAtlasInfo>>::Err(ErrorCode::InvalidData,
                                                            "ImGuiBackend not initialized");
    }
    if (iconAtlases_.empty() || iconAtlases_.size() != iconAtlasTextureIds_.size()) {
        return Result<std::vector<ImGuiIconAtlasInfo>>::Err(
            ErrorCode::InvalidData, "ImGuiBackend icon atlases are not loaded");
    }

    std::vector<ImGuiIconAtlasInfo> infos;
    infos.reserve(iconAtlases_.size());
    for (std::size_t i = 0; i < iconAtlases_.size(); ++i) {
        infos.push_back(ImGuiIconAtlasInfo{
            .textureId = iconAtlasTextureIds_[i],
            .width = iconAtlases_[i]->GetWidth(),
            .height = iconAtlases_[i]->GetHeight(),
        });
    }
    return Result<std::vector<ImGuiIconAtlasInfo>>::Ok(std::move(infos));
}

auto ImGuiBackend::GetNoiseAtlasInfo() const -> Result<ImGuiEffectTextureInfo> {
    if (!initialized_) {
        return Result<ImGuiEffectTextureInfo>::Err(ErrorCode::InvalidData,
                                                   "ImGuiBackend not initialized");
    }
    if (!noiseAtlasTextureId_.IsValid()) {
        return Result<ImGuiEffectTextureInfo>::Err(ErrorCode::InvalidData,
                                                   "ImGuiBackend noise atlas is not loaded");
    }
    return Result<ImGuiEffectTextureInfo>::Ok(ImGuiEffectTextureInfo{
        .textureId = noiseAtlasTextureId_,
        .width = noiseAtlas_.GetWidth(),
        .height = noiseAtlas_.GetHeight(),
    });
}

auto ImGuiBackend::GetShadowAtlasInfo() const -> Result<ImGuiEffectTextureInfo> {
    if (!initialized_) {
        return Result<ImGuiEffectTextureInfo>::Err(ErrorCode::InvalidData,
                                                   "ImGuiBackend not initialized");
    }
    if (!shadowAtlasTextureId_.IsValid()) {
        return Result<ImGuiEffectTextureInfo>::Err(ErrorCode::InvalidData,
                                                   "ImGuiBackend shadow atlas is not loaded");
    }
    return Result<ImGuiEffectTextureInfo>::Ok(ImGuiEffectTextureInfo{
        .textureId = shadowAtlasTextureId_,
        .width = shadowAtlas_.GetWidth(),
        .height = shadowAtlas_.GetHeight(),
    });
}

bool ImGuiBackend::WantCaptureMouse() const noexcept {
    return initialized_ && input_.WantCaptureMouse();
}

bool ImGuiBackend::WantCaptureKeyboard() const noexcept {
    return initialized_ && input_.WantCaptureKeyboard();
}

} // namespace duct::imgui_backend
