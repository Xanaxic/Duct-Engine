#pragma once

// Gizmo is the Duct-owned 3-D transform gizmo contract.

#include "engine/core/error/result.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec3.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/editor_widgets/editor_viewport_rect.h"

#include <cstdint>

namespace duct::dgui {
class Canvas;
class Context;
} // namespace duct::dgui

namespace duct::editor_widgets {

enum class GizmoOperation {
    Translate,
    Rotate,
    Scale,
};

enum class GizmoMode {
    Local,
    World,
};

struct GizmoDrawDesc {
    duct::math::float4x4 view{};
    duct::math::float4x4 projection{};
    duct::math::float4x4 objectMatrix{};
    bool orthographic = false;
    GizmoOperation operation = GizmoOperation::Translate;
    GizmoMode mode = GizmoMode::World;
    ViewportRect viewportRect{};
    bool snapEnabled = false;
    duct::math::float3 snapValue{};
    // Duct activation ownership for this frame, decided by the editor viewport input arbiter.
    bool activationAllowed = false;

    // Borrowed pane canvas. Native gizmo drawing stays inside DGUI.
    dgui::Canvas* canvas = nullptr;
    // Borrowed DGUI frame context. Native gizmo drawing stays inside DGUI.
    const dgui::Context* dguiContext = nullptr;
};

struct GizmoResult {
    duct::math::float4x4 objectMatrix{};
    duct::math::float3 scaleDelta{};
    bool uniformScale = false;
    bool hovered = false;
    bool active = false;
    bool started = false;
    bool changed = false;
    bool ended = false;
};

class Gizmo {
  public:
    Gizmo() = default;
    ~Gizmo() = default;

    Gizmo(const Gizmo&) = delete;
    auto operator=(const Gizmo&) -> Gizmo& = delete;
    Gizmo(Gizmo&&) = default;
    auto operator=(Gizmo&&) -> Gizmo& = default;

    /// Draw the gizmo for this frame.
    ///
    /// Must be called while the owning DGUI viewport canvas is active. The
    /// renderer uses desc.viewportRect as the clip/placement region.
    [[nodiscard]] auto Draw(const GizmoDrawDesc& desc) -> Result<GizmoResult>;

  private:
    bool wasActive_ = false; // IsUsing() from the previous frame
};

} // namespace duct::editor_widgets
