#include "engine/ui/editor_widgets/editor_gizmo.h"

#include <imgui.h>

#include "ImGuizmo.h" // NOLINT(build/include_subdir) — vendored header, intentionally bare

#include "engine/core/error/error_code.h"
#include "engine/ui/editor_widgets/gizmo_matrix_adapter.h"
#include "engine/ui/imgui_theme/imgui_theme.h"
#include "engine/ui/imgui_theme/imgui_theme_tokens.h"

#include <string>

namespace duct::editor_widgets {

namespace {

ImGuizmo::OPERATION ToImGuizmoOp(EditorGizmoOperation op) {
    switch (op) {
    case EditorGizmoOperation::Translate:
        return ImGuizmo::TRANSLATE;
    case EditorGizmoOperation::Rotate:
        return ImGuizmo::ROTATE;
    case EditorGizmoOperation::Scale:
        return ImGuizmo::SCALE;
    }
    return ImGuizmo::TRANSLATE;
}

ImGuizmo::MODE ToImGuizmoMode(EditorGizmoMode mode) {
    switch (mode) {
    case EditorGizmoMode::Local:
        return ImGuizmo::LOCAL;
    case EditorGizmoMode::World:
        return ImGuizmo::WORLD;
    }
    return ImGuizmo::WORLD;
}

// Apply theme gizmo colors to ImGuizmo::Style.
// Colors in ImGuizmo::Style::Colors[][] are RGBA float[4].
[[nodiscard]] auto ApplyThemeColors(const imgui_theme::EditorThemeRuntimeStore& store)
    -> Result<void> {
    using Role = imgui_theme::EditorColorRole;
    auto gxResult = imgui_theme::TryColor(store, Role::GizmoX);
    if (gxResult.IsErr()) {
        return Result<void>::Err(gxResult.GetError(), "EditorGizmo::Draw theme GizmoX: " +
                                                          std::string(gxResult.GetMessage()));
    }
    auto gyResult = imgui_theme::TryColor(store, Role::GizmoY);
    if (gyResult.IsErr()) {
        return Result<void>::Err(gyResult.GetError(), "EditorGizmo::Draw theme GizmoY: " +
                                                          std::string(gyResult.GetMessage()));
    }
    auto gzResult = imgui_theme::TryColor(store, Role::GizmoZ);
    if (gzResult.IsErr()) {
        return Result<void>::Err(gzResult.GetError(), "EditorGizmo::Draw theme GizmoZ: " +
                                                          std::string(gzResult.GetMessage()));
    }
    const auto gx = std::move(gxResult).Unwrap();
    const auto gy = std::move(gyResult).Unwrap();
    const auto gz = std::move(gzResult).Unwrap();

    ImGuizmo::Style& style = ImGuizmo::GetStyle();

    // DIRECTION_X = 0, DIRECTION_Y = 1, DIRECTION_Z = 2
    // PLANE_X = 3, PLANE_Y = 4, PLANE_Z = 5
    // SELECTION = 6  (leave default)

    auto setColor = [](ImVec4& dst, const duct::math::float4& src) {
        dst.x = src.x;
        dst.y = src.y;
        dst.z = src.z;
        dst.w = src.w;
    };

    setColor(style.Colors[ImGuizmo::DIRECTION_X], gx);
    setColor(style.Colors[ImGuizmo::DIRECTION_Y], gy);
    setColor(style.Colors[ImGuizmo::DIRECTION_Z], gz);

    // Plane colors: slightly transparent version of the axis color.
    duct::math::float4 gxA{gx.x, gx.y, gx.z, 0.38F};
    duct::math::float4 gyA{gy.x, gy.y, gy.z, 0.38F};
    duct::math::float4 gzA{gz.x, gz.y, gz.z, 0.38F};
    setColor(style.Colors[ImGuizmo::PLANE_X], gxA);
    setColor(style.Colors[ImGuizmo::PLANE_Y], gyA);
    setColor(style.Colors[ImGuizmo::PLANE_Z], gzA);
    return Result<void>::Ok();
}

} // namespace

auto EditorGizmo::Draw(const EditorGizmoDrawDesc& desc) -> Result<EditorGizmoResult> {
    // ImGui context must be active; if not, ImGui::GetCurrentContext() returns null.
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<EditorGizmoResult>::Err(
            ErrorCode::InvalidData,
            "EditorGizmo::Draw: no active ImGui context — must be called inside an ImGui frame");
    }

    // Apply theme gizmo colors before drawing.
    if (desc.theme != nullptr) {
        auto themeResult = ApplyThemeColors(*desc.theme);
        if (themeResult.IsErr()) {
            return Result<EditorGizmoResult>::Err(themeResult.GetError(),
                                                  std::string(themeResult.GetMessage()));
        }
    }

    // Set up ImGuizmo viewport region.
    ImGuizmo::SetRect(desc.viewportRect.x, desc.viewportRect.y, desc.viewportRect.width,
                      desc.viewportRect.height);
    ImGuizmo::SetDrawlist(ImGui::GetWindowDrawList());

    float viewMat[16];
    float projMat[16];
    float objMat[16];
    gizmo_matrix_adapter::ToImGuizmoMatrix(desc.view, viewMat);
    gizmo_matrix_adapter::ToImGuizmoMatrix(desc.projection, projMat);
    gizmo_matrix_adapter::ToImGuizmoMatrix(desc.objectMatrix, objMat);

    // Snap values (only passed to ImGuizmo when snapEnabled).
    const float snap[3] = {desc.snapValue.x, desc.snapValue.y, desc.snapValue.z};
    const float* snapPtr = desc.snapEnabled ? snap : nullptr;

    const bool changed = ImGuizmo::Manipulate(viewMat, projMat, ToImGuizmoOp(desc.operation),
                                              ToImGuizmoMode(desc.mode), objMat,
                                              nullptr, // deltaMatrix — unused
                                              snapPtr);

    const bool nowActive = ImGuizmo::IsUsing();
    const bool hovered = ImGuizmo::IsOver();

    EditorGizmoResult result;
    result.hovered = hovered;
    result.active = nowActive;
    result.started = nowActive && !wasActive_;
    result.ended = !nowActive && wasActive_;
    result.changed = changed;

    if (changed) {
        result.objectMatrix = gizmo_matrix_adapter::FromImGuizmoMatrix(objMat);
    } else {
        result.objectMatrix = desc.objectMatrix;
    }

    wasActive_ = nowActive;
    return Result<EditorGizmoResult>::Ok(result);
}

} // namespace duct::editor_widgets
