#include "engine/ui/editor_widgets/gizmo_matrix_adapter.h"

namespace duct::editor_widgets::gizmo_matrix_adapter {

void ToImGuizmoMatrix(const duct::math::float4x4& matrix, float out[16]) noexcept {
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            out[column * 4 + row] = matrix.m[column][row];
        }
    }
}

auto FromImGuizmoMatrix(const float in[16]) noexcept -> duct::math::float4x4 {
    duct::math::float4x4 matrix{};
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            matrix.m[column][row] = in[column * 4 + row];
        }
    }
    return matrix;
}

} // namespace duct::editor_widgets::gizmo_matrix_adapter
