#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec3.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_context.h"

#include <cstdint>

namespace duct::dgui {

enum class GizmoOperation : std::uint8_t {
    Translate,
    Rotate,
    Scale,
};

enum class GizmoMode : std::uint8_t {
    Local,
    World,
};

struct GizmoDesc {
    math::float4x4 view{};
    math::float4x4 projection{};
    math::float4x4 objectMatrix{};
    bool orthographic = false;
    GizmoOperation operation = GizmoOperation::Translate;
    GizmoMode mode = GizmoMode::World;
    Rect viewportRect{};
    bool snapEnabled = false;
    math::float3 snapValue{};
    // Duct activation ownership for this frame, decided by the editor viewport input arbiter.
    bool activationAllowed = false;
};

struct GizmoResult {
    math::float4x4 objectMatrix{};
    // Total signed gesture from activation. Uniform: factor minus one; axis: Scale increment.
    math::float3 scaleDelta{};
    bool uniformScale = false;
    bool hovered = false;
    bool active = false;
    bool changed = false;
};

[[nodiscard]] auto DrawGizmo(Canvas& targetCanvas, const Context& ctx, const GizmoDesc& desc)
    -> Result<GizmoResult>;

struct ViewGizmoDesc {
    math::float4x4 view{};
    Rect viewportRect{};
    float widgetSize = 90.0F;
    std::uint32_t backgroundColor = 0x00000000U;
};

[[nodiscard]] auto DrawViewGizmo(Canvas& targetCanvas, const Context& ctx,
                                 const ViewGizmoDesc& desc) -> Result<void>;

} // namespace duct::dgui
