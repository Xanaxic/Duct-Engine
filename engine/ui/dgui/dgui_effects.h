#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_visual_budget.h"

namespace duct::dgui {

struct DguiCheapShadowDesc {
    DguiRect screenRect{};
    DguiVec2 offset{.x = 0.0F, .y = 2.0F};
    DguiStrokeRole color = DguiStrokeRole::Strong;
    float radius = 8.0F;
    float spread = 8.0F;
    float opacity = 0.18F;
    int layers = 3;
};

struct DguiGradientSurfaceDesc {
    DguiRect screenRect{};
    DguiSurfaceRole top = DguiSurfaceRole::PanelRaised;
    DguiSurfaceRole bottom = DguiSurfaceRole::Panel;
};

struct DguiTextureShadowDesc {
    DguiRect screenRect{};
    DguiVec2 offset{.x = 0.0F, .y = 5.0F};
    DguiTextRole tint = DguiTextRole::Primary;
    float spread = 12.0F;
    float opacity = 0.35F;
};

struct DguiNoiseOverlayDesc {
    DguiRect screenRect{};
    DguiTextRole tint = DguiTextRole::Muted;
    float opacity = 0.08F;
};

struct DguiBlurRequest {
    DguiRect screenRect{};
    float radius = 8.0F;
    float opacity = 0.35F;
};

struct DguiEffectsFrameDesc {
    DguiResolvedQuality quality{};
    int maxOffscreenPasses = 0;
};

struct DguiBlurRequestResult {
    bool accepted = false;
    int offscreenPasses = 0;
    const char* reason = nullptr;
};

struct DguiEffectsFrameStats {
    bool blurRequested = false;
    bool blurAccepted = false;
    int offscreenPasses = 0;
    const char* blurReason = nullptr;
};

class DguiEffectsFrame final {
  public:
    [[nodiscard]] auto Begin(const DguiEffectsFrameDesc& desc) -> Result<void>;
    [[nodiscard]] auto RequestBlur(const DguiBlurRequest& request)
        -> Result<DguiBlurRequestResult>;
    [[nodiscard]] auto BlurRequest() const -> Result<DguiBlurRequest>;
    [[nodiscard]] auto Stats() const noexcept -> DguiEffectsFrameStats;

  private:
    DguiResolvedQuality quality_{};
    DguiBlurRequest blurRequest_{};
    const char* blurReason_ = nullptr;
    int maxOffscreenPasses_ = 0;
    bool begun_ = false;
    bool blurRequested_ = false;
    bool blurAccepted_ = false;
};

[[nodiscard]] auto ValidateDguiCheapShadowDesc(const DguiCheapShadowDesc& desc) -> Result<void>;
[[nodiscard]] auto ValidateDguiGradientSurfaceDesc(const DguiGradientSurfaceDesc& desc)
    -> Result<void>;
[[nodiscard]] auto ValidateDguiTextureShadowDesc(const DguiTextureShadowDesc& desc) -> Result<void>;
[[nodiscard]] auto ValidateDguiNoiseOverlayDesc(const DguiNoiseOverlayDesc& desc) -> Result<void>;
[[nodiscard]] auto ValidateDguiBlurRequest(const DguiBlurRequest& request) -> Result<void>;

} // namespace duct::dgui
