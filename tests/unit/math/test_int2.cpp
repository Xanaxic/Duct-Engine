#include "engine/core/math/math.h"

#include <cassert>

int main() {
    using duct::math::Abs;
    using duct::math::Clamp;
    using duct::math::Dot;
    using duct::math::int2;
    using duct::math::LengthSquared;
    using duct::math::Max;
    using duct::math::Min;
    using duct::math::ToFloat2;
    using duct::math::ToInt2;

    // Basic construction and operators
    int2 a{1, 2}, b{3, 4};

    const int2 sum = a + b;
    assert(sum.x == 4 && sum.y == 6);

    const int2 diff = b - a;
    assert(diff.x == 2 && diff.y == 2);

    assert(a.x * 2 == 2 && a.y * 2 == 4);
    assert(a.x / 1 == 1 && a.y / 1 == 2);

    // Compound assignment
    int2 v{1, 2};
    v += int2{3, 4};
    assert(v.x == 4 && v.y == 6);

    v -= int2{1, 1};
    assert(v.x == 3 && v.y == 5);

    v *= 2;
    assert(v.x == 6 && v.y == 10);

    v /= 2;
    assert(v.x == 3 && v.y == 5);

    // Unary negation
    const int2 neg = -int2{1, -2};
    assert(neg.x == -1 && neg.y == 2);

    // Equality
    assert((int2{1, 2} == int2{1, 2}));
    assert((int2{1, 2} != int2{1, 3}));
    assert((!(int2{1, 2} != int2{1, 2})));

    // Dot
    assert(Dot(int2{1, 2}, int2{3, 4}) == 11);

    // Min / Max / Clamp / Abs
    assert((Min(int2{1, 5}, int2{3, 2}) == int2{1, 2}));
    assert((Max(int2{1, 5}, int2{3, 2}) == int2{3, 5}));
    assert((Clamp(int2{0, 10}, int2{2, 2}, int2{5, 5}) == int2{2, 5}));
    assert((Abs(int2{-1, 2}) == int2{1, 2}));

    // LengthSquared
    assert(LengthSquared(int2{3, 4}) == 25);

    // Conversion
    assert(ToFloat2(int2{1, 2}).x == 1.0F);
    assert(ToFloat2(int2{1, 2}).y == 2.0F);
    assert((ToInt2(ToFloat2(int2{3, 4})) == int2{3, 4}));

    return 0;
}
