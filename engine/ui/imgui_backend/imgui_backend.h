#pragma once

// Public backend facade.  Native context, font, texture and draw-data types
// stay in the backend implementation; consumers exchange only Duct-owned
// descriptors, handles and lifecycle tokens.

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/ui/imgui_backend/imgui_font_assets.h"
#include "engine/ui/ui_runtime/ui_frame_contract.h"
#include "engine/ui/ui_runtime/ui_resource_handles.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace duct::rhi {
class RHIDevice;
class RHICommandList;
} // namespace duct::rhi

namespace duct::platform {
class Window;
struct Event;
} // namespace duct::platform

namespace duct::imgui_backend {

struct UiTextureBudgetDesc {
    static constexpr std::uint32_t kDefaultMaxTextures = 3;
    std::uint32_t maxTextures = kDefaultMaxTextures;
};

struct ImGuiBackendDesc {
    rhi::RHIDevice* device = nullptr;
    std::string shaderDir;
    std::vector<std::string> iconAtlasPaths{};
    std::vector<UiFontAssetDesc> fontAssets{};
    rhi::Format colorFormat = rhi::Format::Undefined;
    std::uint32_t framesInFlight = 0;
    UiTextureBudgetDesc textureBudget{};
};

struct UiIconAtlasInfo {
    ui_runtime::UiTextureHandle texture{};
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

struct UiBackendFinalizedFrameToken {
    std::uint64_t serial = 0;

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return serial != 0; }
    friend constexpr auto operator==(UiBackendFinalizedFrameToken,
                                     UiBackendFinalizedFrameToken) noexcept -> bool = default;
};

struct UiInputCaptureState {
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

    [[nodiscard]] auto BeginFrame(platform::Window& window, float deltaSeconds)
        -> Result<ui_runtime::UiHostFrameToken>;
    [[nodiscard]] auto EndFrame(platform::Window& window, ui_runtime::UiHostFrameToken token)
        -> Result<UiBackendFinalizedFrameToken>;
    [[nodiscard]] auto AbortFrame(ui_runtime::UiHostFrameToken token) -> Result<void>;
    [[nodiscard]] auto DiscardFinalizedFrame(UiBackendFinalizedFrameToken token) -> Result<void>;
    [[nodiscard]] auto Render(rhi::RHICommandList& commandList, std::uint32_t frameSlot,
                              UiBackendFinalizedFrameToken token, std::uint64_t renderFrameSerial)
        -> Result<void>;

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

    [[nodiscard]] auto InputCaptureState() const -> Result<UiInputCaptureState>;

    [[nodiscard]] auto GetFontResolver() noexcept -> ui_theme::IUiFontResolver&;
    [[nodiscard]] auto GetIconAtlasInfos() const -> Result<std::vector<UiIconAtlasInfo>>;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::imgui_backend
