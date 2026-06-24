#include "engine/ui/editor_widgets/gizmo_matrix_adapter.h"

#include <gtest/gtest.h>

TEST(GizmoMatrixAdapter, CopiesDuctColumnMajorStorageToFlatArray) {
    duct::math::float4x4 matrix{};
    float value = 1.0F;
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            matrix.m[column][row] = value;
            value += 1.0F;
        }
    }

    float flat[16]{};
    duct::editor_widgets::gizmo_matrix_adapter::ToImGuizmoMatrix(matrix, flat);

    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            EXPECT_FLOAT_EQ(flat[column * 4 + row], matrix.m[column][row]);
        }
    }
}

TEST(GizmoMatrixAdapter, RoundTripsWithoutTransposing) {
    float flat[16]{};
    for (int i = 0; i < 16; ++i) {
        flat[i] = static_cast<float>(i + 1);
    }

    const duct::math::float4x4 matrix =
        duct::editor_widgets::gizmo_matrix_adapter::FromImGuizmoMatrix(flat);

    float roundTrip[16]{};
    duct::editor_widgets::gizmo_matrix_adapter::ToImGuizmoMatrix(matrix, roundTrip);

    for (int i = 0; i < 16; ++i) {
        EXPECT_FLOAT_EQ(roundTrip[i], flat[i]);
    }
}
