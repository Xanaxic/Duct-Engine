#include "engine/core/math/math.h"

#include <cassert>
#include <cmath>

namespace {
bool AlmostEqual(float a, float b, float epsilon = 1.0e-4F) {
    return std::abs(a - b) <= epsilon;
}
} // namespace

int main() {
    using duct::math::Cross;
    using duct::math::Dot;
    using duct::math::float3;
    using duct::math::float3x3;
    using duct::math::float4x4;
    using duct::math::Length;
    using duct::math::NearlyEqual;
    using duct::math::Normalize;
    using duct::math::Quat;

    // M * Inverse(M) ≈ Identity
    {
        float4x4 m =
            float4x4::TRS(float3{1, 2, 3}, Quat::FromAxisAngle(Normalize(float3{1, 1, 1}), 1.2F),
                          float3{2, 1, 0.5F});
        float4x4 inv = m.Inverse();
        float4x4 product = m * inv;
        assert(NearlyEqual(product, float4x4::Identity(), 1e-3F));
    }

    // float3x3 * Inverse ≈ Identity
    {
        float3x3 m = float3x3::Identity();
        m.m[0][0] = 2.0F;
        m.m[1][1] = 3.0F;
        m.m[2][2] = 1.0F;
        float3x3 inv = m.Inverse();
        float3x3 product = m * inv;
        assert(NearlyEqual(product, float3x3::Identity(), 1e-3F));
    }

    // Normalize(v) → length == 1 or degenerate
    {
        float3 v = Normalize(float3{3, 4, 5});
        float len = Length(v);
        assert(AlmostEqual(len, 1.0F));
    }
    {
        float3 zero = Normalize(float3{0, 0, 0});
        assert(Length(zero) < 1e-6F);
    }

    // Quat → Mat3 → Quat preserves rotation equivalence
    {
        Quat q = Quat::FromAxisAngle(Normalize(float3{0, 1, 0}), 0.75F);
        float3x3 m = ToMat3(q);
        Quat recovered = Quat::FromMat3(m);
        float dot = Dot(q.Normalized(), recovered.Normalized());
        assert(std::abs(dot) > 0.9999F); // same or antipodal
    }

    // Cross(a,b) is orthogonal to both a and b
    {
        float3 a{1, 0, 0};
        float3 b{0, 1, 0};
        float3 c = Cross(a, b);
        assert(std::abs(Dot(c, a)) < 1e-6F);
        assert(std::abs(Dot(c, b)) < 1e-6F);
    }

    // Dot(a,b) = |a||b|cos(theta) — range check
    {
        float3 a{1, 2, 3};
        float3 b{4, 5, 6};
        float d = Dot(a, b);
        float la = Length(a);
        float lb = Length(b);
        assert(d >= -la * lb - 1e-6F && d <= la * lb + 1e-6F);
    }

    return 0;
}
