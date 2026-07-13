#pragma once

#include "../error/result.h"
#include "constants.h"
#include "mat3.h"
#include "math_utils.h"
#include "vec3.h"

#include <cmath>

namespace duct::math {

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

    [[nodiscard]] static constexpr Quat Identity() { return {0.0F, 0.0F, 0.0F, 1.0F}; }

    [[nodiscard]] static inline Quat FromAxisAngle(float3 axis, float angle) {
        const float3 unitAxis = Normalize(axis);
        const float halfAngle = angle * 0.5F;
        const float sinHalf = Sin(halfAngle);
        return {unitAxis.x * sinHalf, unitAxis.y * sinHalf, unitAxis.z * sinHalf, Cos(halfAngle)};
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
            const float s = Sqrt(trace + 1.0F) * 2.0F;
            return {
                (m21 - m12) / s,
                (m02 - m20) / s,
                (m10 - m01) / s,
                0.25F * s,
            };
        }

        if (m00 > m11 && m00 > m22) {
            const float s = Sqrt(1.0F + m00 - m11 - m22) * 2.0F;
            return {
                0.25F * s,
                (m01 + m10) / s,
                (m02 + m20) / s,
                (m21 - m12) / s,
            };
        }

        if (m11 > m22) {
            const float s = Sqrt(1.0F + m11 - m00 - m22) * 2.0F;
            return {
                (m01 + m10) / s,
                0.25F * s,
                (m12 + m21) / s,
                (m02 - m20) / s,
            };
        }

        const float s = Sqrt(1.0F + m22 - m00 - m11) * 2.0F;
        return {
            (m02 + m20) / s,
            (m12 + m21) / s,
            0.25F * s,
            (m10 - m01) / s,
        };
    }

    [[nodiscard]] inline Quat Normalized() const {
        const float magnitude = Sqrt(x * x + y * y + z * z + w * w);
        if (magnitude <= kEpsilon) {
            return Identity();
        }

        const float invMagnitude = 1.0F / magnitude;
        return {x * invMagnitude, y * invMagnitude, z * invMagnitude, w * invMagnitude};
    }

    [[nodiscard]] constexpr Quat Conjugate() const { return {-x, -y, -z, w}; }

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

        const float theta0 = Acos(cosine);
        const float theta = theta0 * t;
        const float sinTheta = Sin(theta);
        const float sinTheta0 = Sin(theta0);

        const float s0 = Cos(theta) - cosine * sinTheta / sinTheta0;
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
             },
             {
                 2.0F * (xy - zw),
                 1.0F - 2.0F * (xx + zz),
                 2.0F * (yz + xw),
             },
             {
                 2.0F * (xz + yw),
                 2.0F * (yz - xw),
                 1.0F - 2.0F * (xx + yy),
             }}};
}

// Normalized Linear Interpolation — cheaper than Slerp, OK for small angles.
[[nodiscard]] inline Quat Nlerp(Quat a, Quat b, float t) {
    a = a.Normalized();
    b = b.Normalized();
    if (Dot(a, b) < 0.0F) {
        b = -b;
    }
    return (a * (1.0F - t) + b * t).Normalized();
}

// Build a rotation that points the +Z axis toward `forward`, with `up` as the
// approximate upward direction. Degenerate inputs are rejected because the basis
// is otherwise not unique.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- reason: forward/up are named camera-space
// direction roles; swapping them produces a wrong but type-valid rotation
[[nodiscard]] inline Result<Quat> TryLookRotation(float3 forward, float3 up = {0.0F, 1.0F, 0.0F}) {
    if (LengthSquared(forward) <= kEpsilon) {
        return Result<Quat>::Err(ErrorCode::InvalidData,
                                 "LookRotation forward vector must be non-zero",
                                 duct::ErrorSubsystem::Core);
    }

    float3 f = Normalize(forward);
    float3 right = Cross(up, f);
    if (LengthSquared(right) <= kEpsilon) {
        return Result<Quat>::Err(ErrorCode::InvalidData,
                                 "LookRotation up vector must not be parallel to forward",
                                 duct::ErrorSubsystem::Core);
    }

    float3 r = Normalize(right);
    float3 u = Cross(f, r);

    float3x3 m{{
        {r.x, r.y, r.z},
        {u.x, u.y, u.z},
        {f.x, f.y, f.z},
    }};
    return Result<Quat>::Ok(Quat::FromMat3(m).Normalized());
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- reason: thin wrapper for TryLookRotation;
// same rationale
[[nodiscard]] inline Quat LookRotation(float3 forward, float3 up = {0.0F, 1.0F, 0.0F}) {
    return TryLookRotation(forward, up).Unwrap();
}

// Shortest-arc rotation from direction `from` to direction `to`.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- reason: from/to are named source/target
// direction roles; swapping them reverses the rotation, which is a semantic error
[[nodiscard]] inline Result<Quat> TryFromToRotation(float3 from, float3 to) {
    if (LengthSquared(from) <= kEpsilon || LengthSquared(to) <= kEpsilon) {
        return Result<Quat>::Err(ErrorCode::InvalidData,
                                 "FromToRotation directions must be non-zero",
                                 duct::ErrorSubsystem::Core);
    }

    float3 f = Normalize(from);
    float3 t = Normalize(to);
    float cosTheta = Dot(f, t);
    cosTheta = cosTheta < -1.0F ? -1.0F : (cosTheta > 1.0F ? 1.0F : cosTheta);

    // Parallel: identity
    if (cosTheta > 0.9999F) {
        return Result<Quat>::Ok(Quat::Identity());
    }
    // Anti-parallel: 180° around perpendicular axis
    if (cosTheta < -0.9999F) {
        float3 axis = Normalize(Cross(float3{1.0F, 0.0F, 0.0F}, f));
        if (LengthSquared(axis) <= kEpsilon) {
            axis = Normalize(Cross(float3{0.0F, 1.0F, 0.0F}, f));
        }
        return Result<Quat>::Ok(Quat::FromAxisAngle(axis, kPi).Normalized());
    }

    float3 axis = Normalize(Cross(f, t));
    float angle = Acos(cosTheta);
    return Result<Quat>::Ok(Quat::FromAxisAngle(axis, angle).Normalized());
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- reason: thin wrapper for
// TryFromToRotation; same rationale
[[nodiscard]] inline Quat FromToRotation(float3 from, float3 to) {
    return TryFromToRotation(from, to).Unwrap();
}

// Extract Euler angles (pitch=X, yaw=Y, roll=Z) in radians.
// Rotation order: intrinsic ZYX (Z*Y*X), same as FromEuler.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- reason: pitch/yaw/roll are named Euler
// angle output roles; swapping them would produce wrong rotation decomposition
inline void ToEuler(Quat q, float& pitch, float& yaw, float& roll) {
    q = q.Normalized();
    float sinRPitch = 2.0F * (q.w * q.x + q.y * q.z);
    float cosRPitch = 1.0F - 2.0F * (q.x * q.x + q.y * q.y);
    pitch = Atan2(sinRPitch, cosRPitch);

    float sinYaw = 2.0F * (q.w * q.y - q.x * q.z);
    sinYaw = sinYaw < -1.0F ? -1.0F : (sinYaw > 1.0F ? 1.0F : sinYaw);
    yaw = Asin(sinYaw);

    float sinRRoll = 2.0F * (q.w * q.z + q.x * q.y);
    float cosRRoll = 1.0F - 2.0F * (q.y * q.y + q.z * q.z);
    roll = Atan2(sinRRoll, cosRRoll);
}

// Decompose quaternion into swing (rotation off twist axis) and twist
// (rotation around twist axis).
[[nodiscard]] inline Result<void> TrySwingTwistDecompose(Quat q, float3 twistAxis, Quat& swing,
                                                         Quat& twist) {
    if (LengthSquared(twistAxis) <= kEpsilon) {
        return Result<void>::Err(ErrorCode::InvalidData, "twist axis must be non-zero",
                                 duct::ErrorSubsystem::Core);
    }

    q = q.Normalized();
    float3 axis = Normalize(twistAxis);

    // Project the rotation vector onto the twist axis
    float3 rotationVector{q.x, q.y, q.z};
    float projection = Dot(rotationVector, axis);

    twist = Quat{axis.x * projection, axis.y * projection, axis.z * projection, q.w};
    if (LengthSquared(float3{twist.x, twist.y, twist.z}) <= kEpsilon && twist.w > 0.0F) {
        twist = Quat::Identity();
    } else {
        twist = twist.Normalized();
    }

    swing = q * twist.Conjugate();
    swing = swing.Normalized();
    return Result<void>::Ok();
}

inline void SwingTwistDecompose(Quat q, float3 twistAxis, Quat& swing, Quat& twist) {
    TrySwingTwistDecompose(q, twistAxis, swing, twist).Unwrap();
}

// Extract axis and angle (in radians) from a quaternion.
[[nodiscard]] inline float3 AngleAxis(Quat q, float& angle) {
    q = q.Normalized();
    if (q.w > 1.0F)
        q.w = 1.0F;
    if (q.w < -1.0F)
        q.w = -1.0F;
    angle = 2.0F * Acos(q.w);
    float sinHalf = Sqrt(1.0F - q.w * q.w);
    if (sinHalf <= kEpsilon) {
        return {1.0F, 0.0F, 0.0F}; // arbitrary axis for zero rotation
    }
    return {q.x / sinHalf, q.y / sinHalf, q.z / sinHalf};
}

// Angular distance (in radians) between two quaternions.
[[nodiscard]] inline float AngularDistance(Quat a, Quat b) {
    a = a.Normalized();
    b = b.Normalized();
    float d = Dot(a, b);
    if (d > 1.0F)
        d = 1.0F;
    if (d < -1.0F)
        d = -1.0F;
    return 2.0F * Acos(std::abs(d));
}

} // namespace duct::math
