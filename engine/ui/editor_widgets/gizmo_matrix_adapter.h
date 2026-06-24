#pragma once

#include "engine/core/math/mat4.h"

namespace duct::editor_widgets::gizmo_matrix_adapter {

void ToImGuizmoMatrix(const duct::math::float4x4& matrix, float out[16]) noexcept;

[[nodiscard]] auto FromImGuizmoMatrix(const float in[16]) noexcept -> duct::math::float4x4;

} // namespace duct::editor_widgets::gizmo_matrix_adapter
