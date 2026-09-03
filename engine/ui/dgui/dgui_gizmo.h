#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec3.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_context.h"

#include <cstdint>

namespace duct::dgui {

enum class DguiGizmoOperation : std::uint8_t {
    Translate,
    Rotate,
    Scale,
};

enum class DguiGizmoMode : std::uint8_t {
    Local,
    World,
};

struct DguiGizmoDesc {
    math::float4x4 view{};
    math::float4x4 projection{};
    math::float4x4 objectMatrix{};
    DguiGizmoOperation operation = DguiGizmoOperation::Translate;
    DguiGizmoMode mode = DguiGizmoMode::World;
    DguiRect viewportRect{};
    bool snapEnabled = false;
    math::float3 snapValue{};
    // Duct activation ownership for this frame, decided by the editor viewport input arbiter.
    bool activationAllowed = false;
};

struct DguiGizmoResult {
    math::float4x4 objectMatrix{};
    bool hovered = false;
    bool active = false;
    bool changed = false;
};

[[nodiscard]] auto DrawGizmo(DguiCanvas& targetCanvas, const DguiContext& ctx,
                             const DguiGizmoDesc& desc) -> Result<DguiGizmoResult>;

struct DguiViewGizmoDesc {
    math::float4x4 view{};
    DguiRect viewportRect{};
    float widgetSize = 90.0F;
    std::uint32_t backgroundColor = 0x00000000U;
};

[[nodiscard]] auto DrawViewGizmo(DguiCanvas& targetCanvas, const DguiContext& ctx,
                                 const DguiViewGizmoDesc& desc) -> Result<void>;

} // namespace duct::dgui
