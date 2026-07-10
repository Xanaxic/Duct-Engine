#pragma once

// duct_imgui_backend — public facade (E1).
//
// ImGuiBackend composes the five backend pieces into one lifecycle object that
// the editor render path (E2) drives:
//
//   ImGuiContextOwner   — context create/destroy, docking on, viewports off
//   ImGuiFontAtlas      — font atlas -> RHI texture upload
//   ImGuiTextureRegistry — stable UiTextureId -> per-frame-slot bind groups
//   ImGuiRhiRenderer    — draw-data repack + pipeline + DrawIndexed
//   ImGuiPlatformInput  — platform::Event -> ImGui IO, IME, capture flags
//
// The backend only ever uses Duct's platform + rhi + core abstractions and the
// Dear ImGui public API.  It never includes SDL or Vulkan headers.
//
// Frame protocol (driven by the render path):
//   BeginFrame(window, dt)  -> NewFrame metrics + ImGui::NewFrame
//   ... caller issues ImGui:: UI calls ...
//   EndFrame(window)        -> sync OS cursor + ImGui::Render + reconcile IME
//   Render(cmdList, slot)   -> record draw data into the command list
//
// Construction order guarantees the context exists before atlas/renderer.

#include "engine/core/error/result.h"
#include "engine/ui/imgui_backend/imgui_context.h"
#include "engine/ui/imgui_backend/imgui_font_atlas.h"
#include "engine/ui/imgui_backend/imgui_font_registry.h"
#include "engine/ui/imgui_backend/imgui_platform_input.h"
#include "engine/ui/imgui_backend/imgui_rhi_renderer.h"
#include "engine/ui/imgui_backend/imgui_texture_asset.h"
#include "engine/ui/imgui_backend/imgui_texture_registry.h"

#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_types.h"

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

struct ImGuiTextureBudgetDesc {
    std::uint32_t maxTextures = ImGuiTextureRegistry::kMaxUiTexturesE7;
};

struct ImGuiBackendDesc {
    rhi::RHIDevice* device = nullptr;
    std::string shaderDir;                     // directory containing "imgui/*.spv"
    std::vector<std::string> iconAtlasPaths{}; // optional ordered PNG atlases for editor icons
    std::string noiseAtlasPath;                // optional PNG atlas for Product-tier DGUI noise
    std::string shadowAtlasPath;               // optional PNG atlas for Product-tier DGUI shadow
    std::vector<ImGuiFontAssetDesc> fontAssets{};
    rhi::Format colorFormat = rhi::Format::Undefined; // target attachment format
    std::uint32_t framesInFlight = 0;                 // from FrameResourceContext.framesInFlight
    ImGuiTextureBudgetDesc textureBudget{};
};

struct ImGuiIconAtlasInfo {
    UiTextureId textureId{};
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

struct ImGuiEffectTextureInfo {
    UiTextureId textureId{};
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

class ImGuiBackend {
  public:
    ImGuiBackend() noexcept = default;
    ~ImGuiBackend();

    ImGuiBackend(const ImGuiBackend&) = delete;
    auto operator=(const ImGuiBackend&) -> ImGuiBackend& = delete;
    ImGuiBackend(ImGuiBackend&&) = delete;
    auto operator=(ImGuiBackend&&) -> ImGuiBackend& = delete;

    // Bring up the whole backend: context -> platform input -> font atlas +
    // registry -> renderer.  Registers the font atlas as the first UiTextureId
    // and binds it into ImGui's atlas (SetTexID).
    [[nodiscard]] auto Initialize(const ImGuiBackendDesc& desc) -> Result<void>;

    // Tear everything down in reverse order, while the context is still alive.
    void Shutdown() noexcept;

    // ── Per-frame ────────────────────────────────────────────────────────────

    // Feed a platform event into ImGui IO.  The Result reports processing errors
    // only; after the frame, query WantCaptureMouse() / WantCaptureKeyboard() to
    // decide whether ImGui consumed the input and how the caller should route it.
    [[nodiscard]] auto ProcessEvent(const platform::Event& event) -> Result<void>;

    // Update display metrics + start a new ImGui frame.  `deltaSeconds` > 0.
    [[nodiscard]] auto BeginFrame(platform::Window& window, float deltaSeconds) -> Result<void>;

    // Finalize the ImGui frame: sync the OS cursor request before ImGui::Render,
    // then reconcile IME state after render.
    [[nodiscard]] auto EndFrame(platform::Window& window) -> Result<void>;

    // Record the finalized draw data into a command list already inside a
    // rendering scope, using the given frame slot.
    [[nodiscard]] auto Render(rhi::RHICommandList& commandList, std::uint32_t frameSlot)
        -> Result<void>;

    // Register / update an arbitrary texture (e.g. ViewportColor, used in E3).
    [[nodiscard]] auto RegisterTexture(rhi::TextureHandle texture, rhi::SamplerHandle sampler)
        -> Result<UiTextureId>;
    [[nodiscard]] auto UpdateTexture(UiTextureId id, rhi::TextureHandle texture,
                                     rhi::SamplerHandle sampler, std::uint32_t currentFrameSlot)
        -> Result<void>;

    // Input routing helpers.
    [[nodiscard]] bool WantCaptureMouse() const noexcept;
    [[nodiscard]] bool WantCaptureKeyboard() const noexcept;

    [[nodiscard]] auto GetFontTextureId() const noexcept -> UiTextureId { return fontTextureId_; }
    [[nodiscard]] auto GetFontRegistry() noexcept -> ImGuiFontRegistry& { return fontRegistry_; }
    [[nodiscard]] auto GetFontResolver() noexcept -> imgui_theme::IEditorFontResolver& {
        return fontRegistry_;
    }
    [[nodiscard]] auto GetIconAtlasInfos() const -> Result<std::vector<ImGuiIconAtlasInfo>>;
    [[nodiscard]] auto GetNoiseAtlasInfo() const -> Result<ImGuiEffectTextureInfo>;
    [[nodiscard]] auto GetShadowAtlasInfo() const -> Result<ImGuiEffectTextureInfo>;
    [[nodiscard]] auto GetTextureRegistry() noexcept -> ImGuiTextureRegistry& { return registry_; }

  private:
    bool initialized_ = false;
    bool frameStarted_ = false;
    ImGuiContextOwner context_{};
    ImGuiPlatformInput input_{};
    ImGuiFontRegistry fontRegistry_{};
    ImGuiFontAtlas fontAtlas_{};
    std::vector<std::unique_ptr<ImGuiTextureAsset>> iconAtlases_{};
    ImGuiTextureAsset noiseAtlas_{};
    ImGuiTextureAsset shadowAtlas_{};
    ImGuiTextureRegistry registry_{};
    ImGuiRhiRenderer renderer_{};
    UiTextureId fontTextureId_{};
    std::vector<UiTextureId> iconAtlasTextureIds_{};
    UiTextureId noiseAtlasTextureId_{};
    UiTextureId shadowAtlasTextureId_{};
};

} // namespace duct::imgui_backend
