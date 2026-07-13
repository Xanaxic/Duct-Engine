#pragma once

#include "../error/result.h"

#include "constants.h"
#include "vec3.h"

#include <cmath>

namespace duct::math {

struct float3x3 {
    float m[3][3] = {};

    [[nodiscard]] static constexpr float3x3 Identity() {
        return {{{1.0F, 0.0F, 0.0F}, {0.0F, 1.0F, 0.0F}, {0.0F, 0.0F, 1.0F}}};
    }

    [[nodiscard]] static constexpr float3x3 FromColumns(float3 c0, float3 c1, float3 c2) {
        return {{{c0.x, c0.y, c0.z}, {c1.x, c1.y, c1.z}, {c2.x, c2.y, c2.z}}};
    }

    [[nodiscard]] static constexpr float3x3 FromRows(float3 r0, float3 r1, float3 r2) {
        return {{{r0.x, r1.x, r2.x}, {r0.y, r1.y, r2.y}, {r0.z, r1.z, r2.z}}};
    }

    [[nodiscard]] constexpr float3x3 Transposed() const {
        return {{{m[0][0], m[1][0], m[2][0]},
                 {m[0][1], m[1][1], m[2][1]},
                 {m[0][2], m[1][2], m[2][2]}}};
    }

    [[nodiscard]] constexpr float Determinant() const {
        const float a00 = m[0][0];
        const float a01 = m[1][0];
        const float a02 = m[2][0];
        const float a10 = m[0][1];
        const float a11 = m[1][1];
        const float a12 = m[2][1];
        const float a20 = m[0][2];
        const float a21 = m[1][2];
        const float a22 = m[2][2];

        return a00 * (a11 * a22 - a12 * a21) - a01 * (a10 * a22 - a12 * a20) +
               a02 * (a10 * a21 - a11 * a20);
    }

    [[nodiscard]] inline Result<float3x3> TryInverse() const {
        const float a00 = m[0][0];
        const float a01 = m[1][0];
        const float a02 = m[2][0];
        const float a10 = m[0][1];
        const float a11 = m[1][1];
        const float a12 = m[2][1];
        const float a20 = m[0][2];
        const float a21 = m[1][2];
        const float a22 = m[2][2];

        const float det = Determinant();
        if (std::abs(det) <= kEpsilon) {
            return Result<float3x3>::Err(ErrorCode::InvalidData,
                                         "float3x3 is singular and cannot be inverted",
                                         duct::ErrorSubsystem::Core);
        }

        const float invDet = 1.0F / det;

        const float inv00 = (a11 * a22 - a12 * a21) * invDet;
        const float inv01 = (a02 * a21 - a01 * a22) * invDet;
        const float inv02 = (a01 * a12 - a02 * a11) * invDet;

        const float inv10 = (a12 * a20 - a10 * a22) * invDet;
        const float inv11 = (a00 * a22 - a02 * a20) * invDet;
        const float inv12 = (a02 * a10 - a00 * a12) * invDet;

        const float inv20 = (a10 * a21 - a11 * a20) * invDet;
        const float inv21 = (a01 * a20 - a00 * a21) * invDet;
        const float inv22 = (a00 * a11 - a01 * a10) * invDet;

        return Result<float3x3>::Ok(
            float3x3{{{inv00, inv10, inv20}, {inv01, inv11, inv21}, {inv02, inv12, inv22}}});
    }

    [[nodiscard]] inline float3x3 Inverse() const { return TryInverse().Unwrap(); }
};

[[nodiscard]] constexpr float3 operator*(const float3x3& matrix, float3 vector) {
    return {
        matrix.m[0][0] * vector.x + matrix.m[1][0] * vector.y + matrix.m[2][0] * vector.z,
        matrix.m[0][1] * vector.x + matrix.m[1][1] * vector.y + matrix.m[2][1] * vector.z,
        matrix.m[0][2] * vector.x + matrix.m[1][2] * vector.y + matrix.m[2][2] * vector.z,
    };
}

[[nodiscard]] constexpr float3x3 operator*(const float3x3& lhs, const float3x3& rhs) {
    float3x3 result{};

    for (int column = 0; column < 3; ++column) {
        for (int row = 0; row < 3; ++row) {
            result.m[column][row] = lhs.m[0][row] * rhs.m[column][0] +
                                    lhs.m[1][row] * rhs.m[column][1] +
                                    lhs.m[2][row] * rhs.m[column][2];
        }
    }

    return result;
}

[[nodiscard]] constexpr float3x3 operator-(const float3x3& m) {
    return {{{-m.m[0][0], -m.m[0][1], -m.m[0][2]},
             {-m.m[1][0], -m.m[1][1], -m.m[1][2]},
             {-m.m[2][0], -m.m[2][1], -m.m[2][2]}}};
}

[[nodiscard]] constexpr bool operator==(const float3x3& lhs, const float3x3& rhs) {
    for (int c = 0; c < 3; ++c) {
        for (int r = 0; r < 3; ++r) {
            if (lhs.m[c][r] != rhs.m[c][r])
                return false;
        }
    }
    return true;
}

[[nodiscard]] constexpr bool operator!=(const float3x3& lhs, const float3x3& rhs) {
    return !(lhs == rhs);
}

} // namespace duct::math
