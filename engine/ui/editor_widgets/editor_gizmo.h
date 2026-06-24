#pragma once

// EditorGizmo (PR 9 — E6.8) — adapter for a 3-D transform gizmo.
//
// Public API: exposes no ImGuizmo types.  ImGuizmo headers are ONLY included
// in editor_gizmo.cpp (see docs/engineering/ui-vendor-matrix.md rule R1).
//
// Usage pattern (one call per frame, inside an ImGui window/child):
//
//   EditorGizmoDrawDesc desc;
//   desc.view         = camera.ViewMatrix();
//   desc.projection   = camera.ProjectionMatrix();
//   desc.objectMatrix = worldMatrix;          // from ComposeWorldMatrix(...)
//   desc.operation    = EditorGizmoOperation::Translate;
//   desc.mode         = EditorGizmoMode::World;
//   desc.viewportRect = rect;
//
//   auto result = gizmo_.Draw(desc);
//   if (result.IsOk() && result.Unwrap().ended) {
//       // Commit SetTransformCommand
//   }
//
// Gizmo colors are read from the EditorThemeRuntimeStore (GizmoX / GizmoY /
// GizmoZ roles) and applied before each Draw call so the adapter stays
// data-driven per docs/engineering/ui-vendor-matrix.md rule R2.

#include "engine/core/error/result.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec3.h"
#include "engine/ui/editor_widgets/editor_viewport_rect.h"

namespace duct::imgui_theme {
class EditorThemeRuntimeStore;
} // namespace duct::imgui_theme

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

    // Borrowed — may be nullptr (colors will use ImGuizmo defaults when null).
    const imgui_theme::EditorThemeRuntimeStore* theme = nullptr;
};

struct EditorGizmoResult {
    bool hovered = false;                // ImGuizmo::IsOver()
    bool active = false;                 // ImGuizmo::IsUsing()
    bool started = false;                // active this frame AND was NOT active last frame
    bool changed = false;                // objectMatrix was modified by the gizmo
    bool ended = false;                  // was active last frame AND is NOT active this frame
    duct::math::float4x4 objectMatrix{}; // updated matrix (valid only when changed == true)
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
    /// Must be called inside an active ImGui frame (between ImGui::NewFrame and
    /// ImGui::Render). The gizmo renders into the current ImGui draw list using
    /// desc.viewportRect as the clip/placement region.
    [[nodiscard]] auto Draw(const EditorGizmoDrawDesc& desc) -> Result<EditorGizmoResult>;

  private:
    bool wasActive_ = false; // IsUsing() from the previous frame
};

} // namespace duct::editor_widgets
