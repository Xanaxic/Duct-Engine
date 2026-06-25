#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"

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

struct DguiBlurRequest {
    DguiRect screenRect{};
    float radius = 8.0F;
    float opacity = 0.35F;
};

[[nodiscard]] auto ValidateDguiCheapShadowDesc(const DguiCheapShadowDesc& desc) -> Result<void>;
[[nodiscard]] auto ValidateDguiGradientSurfaceDesc(const DguiGradientSurfaceDesc& desc)
    -> Result<void>;
[[nodiscard]] auto ValidateDguiBlurRequest(const DguiBlurRequest& request) -> Result<void>;

} // namespace duct::dgui
