// EditorGizmo — ImGuizmo adapter implementation.
//
// IMPORTANT: ImGuizmo.h MUST be included ONLY in this .cpp.
// See docs/engineering/ui-vendor-matrix.md rule R1 and spec §9.3 / §19.4.

#include "engine/ui/editor_widgets/editor_gizmo.h"

// ImGuizmo header — PRIVATE to this translation unit.
// If the stub is replaced with the real ImGuizmo source, the include path must
// still resolve through extern/imguizmo/ (see CMakeLists.txt PRIVATE include dir).
#include "ImGuizmo.h" // NOLINT(build/include_subdir) — vendored header, intentionally bare

#include "engine/core/error/error_code.h"
#include "engine/ui/imgui_theme/imgui_theme.h"
#include "engine/ui/imgui_theme/imgui_theme_tokens.h"

#include <imgui.h>

#include <array>
#include <cstring>

namespace duct::editor_widgets {

namespace {

// Convert our column-major float4x4 to a row-major float[16] array that
// ImGuizmo expects (ImGuizmo uses row-major internally).
//
// float4x4::m[col][row] → rowMajor[row*4+col]
void ToImGuizmoMatrix(const duct::math::float4x4& mat, float out[16]) {
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            out[row * 4 + col] = mat.m[col][row];
        }
    }
}

// Convert an ImGuizmo row-major float[16] back to our column-major float4x4.
duct::math::float4x4 FromImGuizmoMatrix(const float in[16]) {
    duct::math::float4x4 mat{};
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            mat.m[col][row] = in[row * 4 + col];
        }
    }
    return mat;
}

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
void ApplyThemeColors(const imgui_theme::EditorThemeRuntimeStore& store) {
    using Role = imgui_theme::EditorColorRole;
    const auto gx = imgui_theme::Color(store, Role::GizmoX);
    const auto gy = imgui_theme::Color(store, Role::GizmoY);
    const auto gz = imgui_theme::Color(store, Role::GizmoZ);

    ImGuizmo::Style& style = ImGuizmo::GetStyle();

    // DIRECTION_X = 0, DIRECTION_Y = 1, DIRECTION_Z = 2
    // PLANE_X = 3, PLANE_Y = 4, PLANE_Z = 5
    // SELECTION = 6  (leave default)

    auto setColor = [](float dst[4], const duct::math::float4& src) {
        dst[0] = src.x;
        dst[1] = src.y;
        dst[2] = src.z;
        dst[3] = src.w;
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
        ApplyThemeColors(*desc.theme);
    }

    // Set up ImGuizmo viewport region.
    ImGuizmo::SetRect(desc.viewportRect.x, desc.viewportRect.y, desc.viewportRect.width,
                      desc.viewportRect.height);
    ImGuizmo::SetDrawlist(ImGui::GetWindowDrawList());

    // Convert matrices to ImGuizmo row-major layout.
    float viewMat[16];
    float projMat[16];
    float objMat[16];
    ToImGuizmoMatrix(desc.view, viewMat);
    ToImGuizmoMatrix(desc.projection, projMat);
    ToImGuizmoMatrix(desc.objectMatrix, objMat);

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
        result.objectMatrix = FromImGuizmoMatrix(objMat);
    } else {
        result.objectMatrix = desc.objectMatrix;
    }

    wasActive_ = nowActive;
    return Result<EditorGizmoResult>::Ok(result);
}

} // namespace duct::editor_widgets
