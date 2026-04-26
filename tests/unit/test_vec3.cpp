#include "engine/core/math/math.h"

#include <cassert>

int main() {
    using duct::math::Cross;
    using duct::math::Dot;
    using duct::math::Lerp;
    using duct::math::Normalize;
    using duct::math::Reflect;
    using duct::math::float3;

    const float3 xAxis{1.0F, 0.0F, 0.0F};
    const float3 yAxis{0.0F, 1.0F, 0.0F};
    const float3 zAxis = Cross(xAxis, yAxis);
    assert(zAxis.x == 0.0F && zAxis.y == 0.0F && zAxis.z == 1.0F);

    assert(Dot(xAxis, yAxis) == 0.0F);

    const float3 normalized = Normalize(float3{0.0F, 3.0F, 0.0F});
    assert(normalized.x == 0.0F && normalized.y == 1.0F && normalized.z == 0.0F);

    const float3 reflected = Reflect(float3{1.0F, -1.0F, 0.0F}, float3{0.0F, 1.0F, 0.0F});
    assert(reflected.x == 1.0F && reflected.y == 1.0F && reflected.z == 0.0F);

    const float3 lerped = Lerp(float3{0.0F, 0.0F, 0.0F}, float3{2.0F, 4.0F, 6.0F}, 0.5F);
    assert(lerped.x == 1.0F && lerped.y == 2.0F && lerped.z == 3.0F);

    // Unary negation
    const float3 neg = -float3{1.0F, -2.0F, 3.0F};
    assert(neg.x == -1.0F && neg.y == 2.0F && neg.z == -3.0F);

    // Equality
    assert((float3{1.0F, 2.0F, 3.0F} == float3{1.0F, 2.0F, 3.0F}));
    assert((float3{1.0F, 2.0F, 3.0F} != float3{1.0F, 2.0F, 4.0F}));
    assert((!(float3{1.0F, 2.0F, 3.0F} != float3{1.0F, 2.0F, 3.0F})));

    // Compound assignment
    float3 v{1.0F, 2.0F, 3.0F};
    v += float3{4.0F, 5.0F, 6.0F};
    assert(v == float3{5.0F, 7.0F, 9.0F});

    v -= float3{1.0F, 1.0F, 1.0F};
    assert(v == float3{4.0F, 6.0F, 8.0F});

    v *= 2.0F;
    assert(v == float3{8.0F, 12.0F, 16.0F});

    v /= 2.0F;
    assert(v == float3{4.0F, 6.0F, 8.0F});

    return 0;
}
