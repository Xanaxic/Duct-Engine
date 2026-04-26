#pragma once

#include "constants.h"
#include "mat3.h"
#include "vec3.h"

#include <cmath>

namespace duct {
namespace math {

struct Quat;

[[nodiscard]] constexpr Quat operator+(Quat lhs, Quat rhs);
[[nodiscard]] constexpr Quat operator*(Quat quaternion, float scalar);
[[nodiscard]] constexpr Quat operator*(float scalar, Quat quaternion);
[[nodiscard]] constexpr Quat operator*(Quat lhs, Quat rhs);
[[nodiscard]] constexpr float Dot(Quat lhs, Quat rhs);

struct Quat {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;
    float w = 1.0F;

    [[nodiscard]] static constexpr Quat Identity() {
        return {0.0F, 0.0F, 0.0F, 1.0F};
    }

    [[nodiscard]] static inline Quat FromAxisAngle(float3 axis, float angle) {
        const float3 unitAxis = Normalize(axis);
        const float halfAngle = angle * 0.5F;
        const float sinHalf = std::sin(halfAngle);
        return {unitAxis.x * sinHalf, unitAxis.y * sinHalf, unitAxis.z * sinHalf,
            std::cos(halfAngle)};
    }

    [[nodiscard]] static inline Quat FromEuler(float pitch, float yaw, float roll) {
        const Quat qx = FromAxisAngle(float3{1.0F, 0.0F, 0.0F}, pitch);
        const Quat qy = FromAxisAngle(float3{0.0F, 1.0F, 0.0F}, yaw);
        const Quat qz = FromAxisAngle(float3{0.0F, 0.0F, 1.0F}, roll);
        return (qz * qy * qx).Normalized();
    }

    [[nodiscard]] static inline Quat FromMat3(const float3x3& matrix) {
        const float m00 = matrix.m[0][0];
        const float m01 = matrix.m[1][0];
        const float m02 = matrix.m[2][0];
        const float m10 = matrix.m[0][1];
        const float m11 = matrix.m[1][1];
        const float m12 = matrix.m[2][1];
        const float m20 = matrix.m[0][2];
        const float m21 = matrix.m[1][2];
        const float m22 = matrix.m[2][2];

        const float trace = m00 + m11 + m22;
        if (trace > 0.0F) {
            const float s = std::sqrt(trace + 1.0F) * 2.0F;
            return {
                (m21 - m12) / s,
                (m02 - m20) / s,
                (m10 - m01) / s,
                0.25F * s,
            };
        }

        if (m00 > m11 && m00 > m22) {
            const float s = std::sqrt(1.0F + m00 - m11 - m22) * 2.0F;
            return {
                0.25F * s,
                (m01 + m10) / s,
                (m02 + m20) / s,
                (m21 - m12) / s,
            };
        }

        if (m11 > m22) {
            const float s = std::sqrt(1.0F + m11 - m00 - m22) * 2.0F;
            return {
                (m01 + m10) / s,
                0.25F * s,
                (m12 + m21) / s,
                (m02 - m20) / s,
            };
        }

        const float s = std::sqrt(1.0F + m22 - m00 - m11) * 2.0F;
        return {
            (m02 + m20) / s,
            (m12 + m21) / s,
            0.25F * s,
            (m10 - m01) / s,
        };
    }

    [[nodiscard]] inline Quat Normalized() const {
        const float magnitude = std::sqrt(x * x + y * y + z * z + w * w);
        if (magnitude <= kEpsilon) {
            return Identity();
        }

        const float invMagnitude = 1.0F / magnitude;
        return {x * invMagnitude, y * invMagnitude, z * invMagnitude, w * invMagnitude};
    }

    [[nodiscard]] constexpr Quat Conjugate() const {
        return {-x, -y, -z, w};
    }

    [[nodiscard]] inline Quat Inverse() const {
        const float sqrMagnitude = x * x + y * y + z * z + w * w;
        if (sqrMagnitude <= kEpsilon) {
            return Identity();
        }

        const float invSqrMagnitude = 1.0F / sqrMagnitude;
        const Quat conjugate = Conjugate();
        return {conjugate.x * invSqrMagnitude, conjugate.y * invSqrMagnitude,
            conjugate.z * invSqrMagnitude, conjugate.w * invSqrMagnitude};
    }

    [[nodiscard]] static inline Quat Slerp(const Quat& a, const Quat& b, float t) {
        Quat start = a.Normalized();
        Quat end = b.Normalized();

        float cosine = Dot(start, end);
        if (cosine < 0.0F) {
            end = {-end.x, -end.y, -end.z, -end.w};
            cosine = -cosine;
        }

        if (cosine > 0.9995F) {
            const Quat linear{
                start.x + (end.x - start.x) * t,
                start.y + (end.y - start.y) * t,
                start.z + (end.z - start.z) * t,
                start.w + (end.w - start.w) * t,
            };
            return linear.Normalized();
        }

        const float theta0 = std::acos(cosine);
        const float theta = theta0 * t;
        const float sinTheta = std::sin(theta);
        const float sinTheta0 = std::sin(theta0);

        const float s0 = std::cos(theta) - cosine * sinTheta / sinTheta0;
        const float s1 = sinTheta / sinTheta0;

        return {
            s0 * start.x + s1 * end.x,
            s0 * start.y + s1 * end.y,
            s0 * start.z + s1 * end.z,
            s0 * start.w + s1 * end.w,
        };
    }

    [[nodiscard]] inline float3 RotateVector(const float3& vector) const {
        const Quat pure{vector.x, vector.y, vector.z, 0.0F};
        const Quat rotated = (*this) * pure * Inverse();
        return {rotated.x, rotated.y, rotated.z};
    }
};

[[nodiscard]] constexpr Quat operator+(Quat lhs, Quat rhs) {
    return {lhs.x + rhs.x, lhs.y + rhs.y, lhs.z + rhs.z, lhs.w + rhs.w};
}

[[nodiscard]] constexpr Quat operator*(Quat quaternion, float scalar) {
    return {quaternion.x * scalar, quaternion.y * scalar, quaternion.z * scalar,
        quaternion.w * scalar};
}

[[nodiscard]] constexpr Quat operator*(float scalar, Quat quaternion) {
    return quaternion * scalar;
}

[[nodiscard]] constexpr Quat operator*(Quat lhs, Quat rhs) {
    return {
        lhs.w * rhs.x + lhs.x * rhs.w + lhs.y * rhs.z - lhs.z * rhs.y,
        lhs.w * rhs.y - lhs.x * rhs.z + lhs.y * rhs.w + lhs.z * rhs.x,
        lhs.w * rhs.z + lhs.x * rhs.y - lhs.y * rhs.x + lhs.z * rhs.w,
        lhs.w * rhs.w - lhs.x * rhs.x - lhs.y * rhs.y - lhs.z * rhs.z,
    };
}

[[nodiscard]] constexpr float Dot(Quat lhs, Quat rhs) {
    return lhs.x * rhs.x + lhs.y * rhs.y + lhs.z * rhs.z + lhs.w * rhs.w;
}

[[nodiscard]] constexpr Quat operator-(Quat value) {
    return {-value.x, -value.y, -value.z, -value.w};
}

[[nodiscard]] constexpr bool operator==(Quat lhs, Quat rhs) {
    return lhs.x == rhs.x && lhs.y == rhs.y && lhs.z == rhs.z && lhs.w == rhs.w;
}

[[nodiscard]] constexpr bool operator!=(Quat lhs, Quat rhs) {
    return !(lhs == rhs);
}

[[nodiscard]] inline float3x3 ToMat3(Quat quaternion) {
    quaternion = quaternion.Normalized();

    const float xx = quaternion.x * quaternion.x;
    const float yy = quaternion.y * quaternion.y;
    const float zz = quaternion.z * quaternion.z;
    const float xy = quaternion.x * quaternion.y;
    const float xz = quaternion.x * quaternion.z;
    const float yz = quaternion.y * quaternion.z;
    const float xw = quaternion.x * quaternion.w;
    const float yw = quaternion.y * quaternion.w;
    const float zw = quaternion.z * quaternion.w;

    return {{{
        1.0F - 2.0F * (yy + zz),
        2.0F * (xy + zw),
        2.0F * (xz - yw),
    }, {
        2.0F * (xy - zw),
        1.0F - 2.0F * (xx + zz),
        2.0F * (yz + xw),
    }, {
        2.0F * (xz + yw),
        2.0F * (yz - xw),
        1.0F - 2.0F * (xx + yy),
    }}};
}

} // namespace math
} // namespace duct
