#pragma once

// EditorGizmo is the Duct-owned 3-D transform gizmo contract.

#include "engine/core/error/result.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec3.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/editor_widgets/editor_viewport_rect.h"

#include <cstdint>

namespace duct::dgui {
class DguiCanvas;
class DguiContext;
} // namespace duct::dgui

namespace duct::editor_widgets {

enum class EditorGizmoOperation {
    Translate,
    Rotate,
    Scale,
};

enum class EditorGizmoMode {
    Local,
    World,
};

struct EditorGizmoDrawDesc {
    duct::math::float4x4 view{};
    duct::math::float4x4 projection{};
    duct::math::float4x4 objectMatrix{};
    EditorGizmoOperation operation = EditorGizmoOperation::Translate;
    EditorGizmoMode mode = EditorGizmoMode::World;
    EditorViewportRect viewportRect{};
    bool snapEnabled = false;
    duct::math::float3 snapValue{};
    // Duct activation ownership for this frame, decided by the editor viewport input arbiter.
    bool activationAllowed = false;

    // Borrowed pane canvas. Native gizmo drawing stays inside DGUI.
    dgui::DguiCanvas* canvas = nullptr;
    // Borrowed DGUI frame context. Native gizmo drawing stays inside DGUI.
    const dgui::DguiContext* dguiContext = nullptr;
};

struct EditorGizmoResult {
    duct::math::float4x4 objectMatrix{};
    bool hovered = false;
    bool active = false;
    bool started = false;
    bool changed = false;
    bool ended = false;
    std::uint8_t reservedPadding[11]{};
};

class EditorGizmo {
  public:
    EditorGizmo() = default;
    ~EditorGizmo() = default;

    EditorGizmo(const EditorGizmo&) = delete;
    auto operator=(const EditorGizmo&) -> EditorGizmo& = delete;
    EditorGizmo(EditorGizmo&&) = default;
    auto operator=(EditorGizmo&&) -> EditorGizmo& = default;

    /// Draw the gizmo for this frame.
    ///
    /// Must be called while the owning DGUI viewport canvas is active. The
    /// renderer uses desc.viewportRect as the clip/placement region.
    [[nodiscard]] auto Draw(const EditorGizmoDrawDesc& desc) -> Result<EditorGizmoResult>;

  private:
    bool wasActive_ = false; // IsUsing() from the previous frame
};

} // namespace duct::editor_widgets
