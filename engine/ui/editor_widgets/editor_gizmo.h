#pragma once

// EditorGizmo is the adapter for the 3-D transform gizmo.
// Public API exposes no ImGuizmo types; the vendored header is private to the
// implementation.

#include "engine/core/error/result.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec3.h"
#include "engine/ui/editor_widgets/editor_viewport_rect.h"

#include <cstdint>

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
    /// Must be called inside an active ImGui frame (between ImGui::NewFrame and
    /// ImGui::Render). The gizmo renders into the current ImGui draw list using
    /// desc.viewportRect as the clip/placement region.
    [[nodiscard]] auto Draw(const EditorGizmoDrawDesc& desc) -> Result<EditorGizmoResult>;

  private:
    bool wasActive_ = false; // IsUsing() from the previous frame
};

} // namespace duct::editor_widgets
