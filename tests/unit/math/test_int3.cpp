#include "engine/core/math/math.h"

#include <cassert>

int main() {
    using duct::math::Abs;
    using duct::math::Clamp;
    using duct::math::Dot;
    using duct::math::int3;
    using duct::math::LengthSquared;
    using duct::math::Max;
    using duct::math::Min;
    using duct::math::ToFloat3;
    using duct::math::ToInt3;

    // Basic construction and operators
    int3 a{1, 2, 3}, b{4, 5, 6};

    const int3 sum = a + b;
    assert(sum.x == 5 && sum.y == 7 && sum.z == 9);

    const int3 diff = b - a;
    assert(diff.x == 3 && diff.y == 3 && diff.z == 3);

    const int3 scaled = a * 2;
    assert(scaled.x == 2 && scaled.y == 4 && scaled.z == 6);

    const int3 divided = a / 1;
    assert(divided.x == 1 && divided.y == 2 && divided.z == 3);

    // Compound assignment
    int3 v{1, 2, 3};
    v += int3{4, 5, 6};
    assert(v.x == 5 && v.y == 7 && v.z == 9);

    v -= int3{1, 1, 1};
    assert(v.x == 4 && v.y == 6 && v.z == 8);

    v *= 2;
    assert(v.x == 8 && v.y == 12 && v.z == 16);

    v /= 2;
    assert(v.x == 4 && v.y == 6 && v.z == 8);

    // Unary negation
    const int3 neg = -int3{1, -2, 3};
    assert(neg.x == -1 && neg.y == 2 && neg.z == -3);

    // Equality
    assert((int3{1, 2, 3} == int3{1, 2, 3}));
    assert((int3{1, 2, 3} != int3{1, 2, 4}));
    assert((!(int3{1, 2, 3} != int3{1, 2, 3})));

    // Dot
    assert(Dot(int3{1, 2, 3}, int3{4, 5, 6}) == 32);

    // Min / Max / Clamp / Abs
    assert((Min(int3{1, 5, 3}, int3{3, 2, 4}) == int3{1, 2, 3}));
    assert((Max(int3{1, 5, 3}, int3{3, 2, 4}) == int3{3, 5, 4}));
    assert((Clamp(int3{0, 10, 5}, int3{2, 2, 2}, int3{5, 5, 5}) == int3{2, 5, 5}));
    assert((Abs(int3{-1, 2, -3}) == int3{1, 2, 3}));

    // LengthSquared
    assert(LengthSquared(int3{1, 2, 2}) == 9);

    // Conversion
    assert(ToFloat3(int3{1, 2, 3}).x == 1.0F);
    assert(ToFloat3(int3{1, 2, 3}).y == 2.0F);
    assert(ToFloat3(int3{1, 2, 3}).z == 3.0F);
    assert((ToInt3(ToFloat3(int3{4, 5, 6})) == int3{4, 5, 6}));

    return 0;
}
