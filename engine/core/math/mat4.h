#pragma once

#include "../error/result.h"

#include "constants.h"
#include "mat3.h"
#include "math_utils.h"
#include "quat.h"
#include "vec3.h"
#include "vec4.h"

#include <cmath>
#include <utility>

namespace duct::math {

namespace detail {

[[nodiscard]] inline float DeterminantFromRowMajor4x4(const float rowMajor[4][4]) {
    float matrix[4][4] = {};
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            matrix[row][column] = rowMajor[row][column];
        }
    }

    float determinant = 1.0F;
    int sign = 1;

    for (int pivotColumn = 0; pivotColumn < 4; ++pivotColumn) {
        int pivotRow = pivotColumn;
        float maxValue = std::abs(matrix[pivotRow][pivotColumn]);

        for (int row = pivotColumn + 1; row < 4; ++row) {
            const float value = std::abs(matrix[row][pivotColumn]);
            if (value > maxValue) {
                maxValue = value;
                pivotRow = row;
            }
        }

        if (maxValue <= kEpsilon) {
            return 0.0F;
        }

        if (pivotRow != pivotColumn) {
            for (int column = 0; column < 4; ++column) {
                std::swap(matrix[pivotRow][column], matrix[pivotColumn][column]);
            }
            sign = -sign;
        }

        const float pivotValue = matrix[pivotColumn][pivotColumn];
        determinant *= pivotValue;

        for (int row = pivotColumn + 1; row < 4; ++row) {
            const float factor = matrix[row][pivotColumn] / pivotValue;
            for (int column = pivotColumn + 1; column < 4; ++column) {
                matrix[row][column] -= factor * matrix[pivotColumn][column];
            }
        }
    }

    return determinant * static_cast<float>(sign);
}

} // namespace detail

struct TRSDecomposition {
    float3 translation{};
    Quat rotation = Quat::Identity();
    float3 scale{1.0F, 1.0F, 1.0F};
    float3 shear{};
    bool hasShear = false;
    bool hasReflection = false;
};

struct alignas(16) float4x4 {
    float m[4][4] = {};

    [[nodiscard]] static constexpr float4x4 Identity() {
        return {{{
                     1.0F,
                     0.0F,
                     0.0F,
                     0.0F,
                 },
                 {
                     0.0F,
                     1.0F,
                     0.0F,
                     0.0F,
                 },
                 {
                     0.0F,
                     0.0F,
                     1.0F,
                     0.0F,
                 },
                 {
                     0.0F,
                     0.0F,
                     0.0F,
                     1.0F,
                 }}};
    }

    [[nodiscard]] static constexpr float4x4 FromColumns(float4 c0, float4 c1, float4 c2,
                                                        float4 c3) {
        return {{{
                     c0.x,
                     c0.y,
                     c0.z,
                     c0.w,
                 },
                 {
                     c1.x,
                     c1.y,
                     c1.z,
                     c1.w,
                 },
                 {
                     c2.x,
                     c2.y,
                     c2.z,
                     c2.w,
                 },
                 {
                     c3.x,
                     c3.y,
                     c3.z,
                     c3.w,
                 }}};
    }

    [[nodiscard]] static inline float4x4 TRS(float3 translation, Quat rotation, float3 scale) {
        const float3x3 rotationMatrix = ToMat3(rotation);

        float4x4 transform = Identity();
        for (int row = 0; row < 3; ++row) {
            transform.m[0][row] = rotationMatrix.m[0][row] * scale.x;
            transform.m[1][row] = rotationMatrix.m[1][row] * scale.y;
            transform.m[2][row] = rotationMatrix.m[2][row] * scale.z;
        }

        transform.m[3][0] = translation.x;
        transform.m[3][1] = translation.y;
        transform.m[3][2] = translation.z;
        return transform;
    }

    // NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- reason: eye/center/up are named
    // camera-space roles; swapping any pair produces a visually wrong but type-valid result — the
    // names are the guard
    [[nodiscard]] static inline Result<float4x4> TryLookAt(float3 eye, float3 center, float3 up) {
        if (LengthSquared(center - eye) <= kEpsilon) {
            return Result<float4x4>::Err(ErrorCode::InvalidData,
                                         "LookAt eye and center must differ",
                                         duct::ErrorSubsystem::Core);
        }

        const float3 forward = Normalize(center - eye);
        const float3 rightBasis = Cross(forward, up);
        if (LengthSquared(rightBasis) <= kEpsilon) {
            return Result<float4x4>::Err(ErrorCode::InvalidData,
                                         "LookAt up vector must not be parallel to view direction",
                                         duct::ErrorSubsystem::Core);
        }

        const float3 right = Normalize(rightBasis);
        const float3 cameraUp = Cross(right, forward);

        float4x4 view = Identity();
        view.m[0][0] = right.x;
        view.m[1][0] = right.y;
        view.m[2][0] = right.z;

        view.m[0][1] = cameraUp.x;
        view.m[1][1] = cameraUp.y;
        view.m[2][1] = cameraUp.z;

        view.m[0][2] = -forward.x;
        view.m[1][2] = -forward.y;
        view.m[2][2] = -forward.z;

        view.m[3][0] = -Dot(right, eye);
        view.m[3][1] = -Dot(cameraUp, eye);
        view.m[3][2] = Dot(forward, eye);
        return Result<float4x4>::Ok(view);
    }

    // NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- reason: same as TryLookAt; thin
    // wrapper
    [[nodiscard]] static inline float4x4 LookAt(float3 eye, float3 center, float3 up) {
        return TryLookAt(eye, center, up).Unwrap();
    }

    // NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- reason: fovY/aspect/zNear/zFar are
    // distinct projection parameters; validated at runtime (fovY in (0,pi), aspect>0, 0<zNear<zFar)
    [[nodiscard]] static inline Result<float4x4>
    TryPerspective(float fovY, float aspect, float zNear,
                   float zFar) { // NOLINT(bugprone-easily-swappable-parameters)
        if (fovY <= kEpsilon || fovY >= kPi) {
            return Result<float4x4>::Err(ErrorCode::InvalidData,
                                         "Perspective fovY must be in (0, pi) radians",
                                         duct::ErrorSubsystem::Core);
        }
        if (aspect <= kEpsilon) {
            return Result<float4x4>::Err(ErrorCode::InvalidData,
                                         "Perspective aspect ratio must be positive",
                                         duct::ErrorSubsystem::Core);
        }
        if (zNear <= kEpsilon || zFar <= zNear) {
            return Result<float4x4>::Err(
                ErrorCode::InvalidData,
                "Perspective requires 0 < zNear < zFar for Vulkan depth [0, 1]",
                duct::ErrorSubsystem::Core);
        }

        const float tanHalfFovY = Tan(fovY * 0.5F);

        float4x4 projection{};
        projection.m[0][0] = 1.0F / (aspect * tanHalfFovY);
        projection.m[1][1] = -1.0F / tanHalfFovY;
        projection.m[2][2] = zFar / (zNear - zFar);
        projection.m[2][3] = -1.0F;
        projection.m[3][2] = (zFar * zNear) / (zNear - zFar);
        return Result<float4x4>::Ok(projection);
    }

    // NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- reason: thin wrapper for
    // TryPerspective; same rationale
    [[nodiscard]] static inline float4x4
    Perspective(float fovY, float aspect, float zNear,
                float zFar) { // NOLINT(bugprone-easily-swappable-parameters)
        return TryPerspective(fovY, aspect, zNear, zFar).Unwrap();
    }

    // NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- reason:
    // left/right/bottom/top/zNear/zFar are named orthographic frustum planes; swapping any pair
    // inverts the projection axis
    [[nodiscard]] static inline float4x4
    Ortho(float left, float right, float bottom, float top, float zNear,
          float zFar) { // NOLINT(bugprone-easily-swappable-parameters)
        float4x4 orthographic = Identity();

        orthographic.m[0][0] = 2.0F / (right - left);
        orthographic.m[1][1] = 2.0F / (bottom - top);
        orthographic.m[2][2] = 1.0F / (zNear - zFar);
        orthographic.m[3][0] = -(right + left) / (right - left);
        orthographic.m[3][1] = -(bottom + top) / (bottom - top);
        orthographic.m[3][2] = zNear / (zNear - zFar);

        return orthographic;
    }

    [[nodiscard]] constexpr float4x4 Transposed() const {
        float4x4 transposed{};
        for (int column = 0; column < 4; ++column) {
            for (int row = 0; row < 4; ++row) {
                transposed.m[column][row] = m[row][column];
            }
        }
        return transposed;
    }

    [[nodiscard]] inline float Determinant() const {
        float rowMajor[4][4] = {};
        for (int row = 0; row < 4; ++row) {
            for (int column = 0; column < 4; ++column) {
                rowMajor[row][column] = m[column][row];
            }
        }

        return detail::DeterminantFromRowMajor4x4(rowMajor);
    }

    [[nodiscard]] inline Result<float4x4> TryInverse() const {
        float augmented[4][8] = {};

        for (int row = 0; row < 4; ++row) {
            for (int column = 0; column < 4; ++column) {
                augmented[row][column] = m[column][row];
            }
            augmented[row][row + 4] = 1.0F;
        }

        for (int pivotColumn = 0; pivotColumn < 4; ++pivotColumn) {
            int pivotRow = pivotColumn;
            float maxValue = std::abs(augmented[pivotRow][pivotColumn]);

            for (int row = pivotColumn + 1; row < 4; ++row) {
                const float value = std::abs(augmented[row][pivotColumn]);
                if (value > maxValue) {
                    maxValue = value;
                    pivotRow = row;
                }
            }

            if (maxValue <= kEpsilon) {
                return Result<float4x4>::Err(ErrorCode::InvalidData,
                                             "float4x4 is singular and cannot be inverted",
                                             duct::ErrorSubsystem::Core);
            }

            if (pivotRow != pivotColumn) {
                for (int column = 0; column < 8; ++column) {
                    std::swap(augmented[pivotRow][column], augmented[pivotColumn][column]);
                }
            }

            const float pivotValue = augmented[pivotColumn][pivotColumn];
            for (int column = 0; column < 8; ++column) {
                augmented[pivotColumn][column] /= pivotValue;
            }

            for (int row = 0; row < 4; ++row) {
                if (row == pivotColumn) {
                    continue;
                }

                const float factor = augmented[row][pivotColumn];
                for (int column = 0; column < 8; ++column) {
                    augmented[row][column] -= factor * augmented[pivotColumn][column];
                }
            }
        }

        float4x4 inverse{};
        for (int row = 0; row < 4; ++row) {
            for (int column = 0; column < 4; ++column) {
                inverse.m[column][row] = augmented[row][column + 4];
            }
        }

        return Result<float4x4>::Ok(inverse);
    }

    [[nodiscard]] inline float4x4 Inverse() const { return TryInverse().Unwrap(); }

    [[nodiscard]] constexpr float3 GetTranslation() const { return {m[3][0], m[3][1], m[3][2]}; }

    [[nodiscard]] inline float3 GetScale() const { return Decompose().scale; }

    [[nodiscard]] inline Quat GetRotation() const { return Decompose().rotation; }

    [[nodiscard]] inline Result<TRSDecomposition> TryDecompose() const {
        if (std::abs(m[0][3]) > kEpsilon || std::abs(m[1][3]) > kEpsilon ||
            std::abs(m[2][3]) > kEpsilon || std::abs(m[3][3] - 1.0F) > kEpsilon) {
            return Result<TRSDecomposition>::Err(
                ErrorCode::InvalidData,
                "float4x4 contains perspective terms and cannot be decomposed as TRS",
                duct::ErrorSubsystem::Core);
        }

        TRSDecomposition result;
        result.translation = GetTranslation();

        float3 basisX{m[0][0], m[0][1], m[0][2]};
        float3 basisY{m[1][0], m[1][1], m[1][2]};
        float3 basisZ{m[2][0], m[2][1], m[2][2]};

        result.scale.x = Length(basisX);
        if (result.scale.x <= kEpsilon) {
            return Result<TRSDecomposition>::Err(
                ErrorCode::InvalidData,
                "float4x4 has zero X scale and cannot be decomposed uniquely",
                duct::ErrorSubsystem::Core);
        }
        basisX /= result.scale.x;

        const float shearXY = Dot(basisX, basisY);
        basisY -= basisX * shearXY;
        result.scale.y = Length(basisY);
        if (result.scale.y <= kEpsilon) {
            return Result<TRSDecomposition>::Err(
                ErrorCode::InvalidData,
                "float4x4 has zero Y scale and cannot be decomposed uniquely",
                duct::ErrorSubsystem::Core);
        }
        basisY /= result.scale.y;
        result.shear.x = shearXY / result.scale.y;

        const float shearXZ = Dot(basisX, basisZ);
        basisZ -= basisX * shearXZ;
        const float shearYZ = Dot(basisY, basisZ);
        basisZ -= basisY * shearYZ;
        result.scale.z = Length(basisZ);
        if (result.scale.z <= kEpsilon) {
            return Result<TRSDecomposition>::Err(
                ErrorCode::InvalidData,
                "float4x4 has zero Z scale and cannot be decomposed uniquely",
                duct::ErrorSubsystem::Core);
        }
        basisZ /= result.scale.z;
        result.shear.y = shearXZ / result.scale.z;
        result.shear.z = shearYZ / result.scale.z;

        result.hasShear = std::abs(result.shear.x) > kEpsilon ||
                          std::abs(result.shear.y) > kEpsilon ||
                          std::abs(result.shear.z) > kEpsilon;

        float3x3 rotationBasis = float3x3::FromColumns(basisX, basisY, basisZ);
        if (rotationBasis.Determinant() < 0.0F) {
            result.hasReflection = true;
            result.scale.x = -result.scale.x;
            result.shear.x = -result.shear.x;
            result.shear.y = -result.shear.y;
            basisX = -basisX;
            rotationBasis = float3x3::FromColumns(basisX, basisY, basisZ);
        }

        result.rotation = Quat::FromMat3(rotationBasis).Normalized();
        return Result<TRSDecomposition>::Ok(result);
    }

    [[nodiscard]] inline TRSDecomposition Decompose() const { return TryDecompose().Unwrap(); }
};

static_assert(alignof(float4x4) == 16);
static_assert(sizeof(float4x4) == 64);

[[nodiscard]] constexpr float4x4 operator*(const float4x4& lhs, const float4x4& rhs) {
    float4x4 result{};

    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            result.m[column][row] =
                lhs.m[0][row] * rhs.m[column][0] + lhs.m[1][row] * rhs.m[column][1] +
                lhs.m[2][row] * rhs.m[column][2] + lhs.m[3][row] * rhs.m[column][3];
        }
    }

    return result;
}

[[nodiscard]] constexpr float4 operator*(const float4x4& matrix, float4 vector) {
    return {
        matrix.m[0][0] * vector.x + matrix.m[1][0] * vector.y + matrix.m[2][0] * vector.z +
            matrix.m[3][0] * vector.w,
        matrix.m[0][1] * vector.x + matrix.m[1][1] * vector.y + matrix.m[2][1] * vector.z +
            matrix.m[3][1] * vector.w,
        matrix.m[0][2] * vector.x + matrix.m[1][2] * vector.y + matrix.m[2][2] * vector.z +
            matrix.m[3][2] * vector.w,
        matrix.m[0][3] * vector.x + matrix.m[1][3] * vector.y + matrix.m[2][3] * vector.z +
            matrix.m[3][3] * vector.w,
    };
}

[[nodiscard]] constexpr bool operator==(const float4x4& lhs, const float4x4& rhs) {
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            if (lhs.m[c][r] != rhs.m[c][r])
                return false;
        }
    }
    return true;
}

[[nodiscard]] constexpr bool operator!=(const float4x4& lhs, const float4x4& rhs) {
    return !(lhs == rhs);
}

} // namespace duct::math
