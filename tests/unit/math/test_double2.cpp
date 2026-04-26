#include "engine/core/math/math.h"

#include <cassert>
#include <cmath>

static bool AlmostEqual(double a, double b) {
    return std::abs(a - b) < 1.0e-12;
}

int main() {
    using duct::math::Abs;
    using duct::math::Ceil;
    using duct::math::Clamp;
    using duct::math::Distance;
    using duct::math::DistanceSquared;
    using duct::math::Dot;
    using duct::math::Floor;
    using duct::math::LengthSquared;
    using duct::math::Lerp;
    using duct::math::Max;
    using duct::math::Min;
    using duct::math::Normalize;
    using duct::math::Round;
    using duct::math::ToFloat2;
    using duct::math::ToDouble2;
    using duct::math::double2;

    const double2 a{1.0, 2.0};
    const double2 b{3.0, 4.0};

    // Arithmetic
    const double2 sum = a + b;
    assert(sum.x == 4.0 && sum.y == 6.0);
    const double2 diff = b - a;
    assert(diff.x == 2.0 && diff.y == 2.0);
    assert(Dot(a, b) == 11.0);
    assert(AlmostEqual(Length(double2{3.0, 4.0}), 5.0));

    const double2 n = Normalize(double2{0.0, 5.0});
    assert(AlmostEqual(n.x, 0.0) && AlmostEqual(n.y, 1.0));

    const double2 mid = Lerp(a, b, 0.5);
    assert(mid.x == 2.0 && mid.y == 3.0);

    // Unary negation
    const double2 neg = -double2{1.0, -2.0};
    assert(neg.x == -1.0 && neg.y == 2.0);

    // Equality
    assert((double2{1.0, 2.0} == double2{1.0, 2.0}));
    assert((double2{1.0, 2.0} != double2{1.0, 3.0}));

    // Compound assignment
    double2 v{1.0, 2.0};
    v += double2{3.0, 4.0};
    assert((v == double2{4.0, 6.0}));
    v -= double2{1.0, 1.0};
    assert((v == double2{3.0, 5.0}));
    v *= 2.0;
    assert((v == double2{6.0, 10.0}));
    v /= 2.0;
    assert((v == double2{3.0, 5.0}));

    // Utility functions
    assert(LengthSquared(double2{3.0, 4.0}) == 25.0);
    assert(AlmostEqual(Distance(double2{0, 0}, double2{3, 4}), 5.0));
    assert(DistanceSquared(double2{0, 0}, double2{3, 4}) == 25.0);

    // Min/Max/Clamp/Abs
    assert((Min(double2{1, 5}, double2{3, 2}) == double2{1, 2}));
    assert((Max(double2{1, 5}, double2{3, 2}) == double2{3, 5}));
    assert((Clamp(double2{0, 10}, double2{2, 2}, double2{5, 5}) == double2{2, 5}));
    assert((Abs(double2{-1, 2}) == double2{1, 2}));

    // Floor/Ceil/Round
    assert((Floor(double2{1.7, -1.2}) == double2{1.0, -2.0}));
    assert((Ceil(double2{1.7, -1.2}) == double2{2.0, -1.0}));
    assert((Round(double2{1.7, 1.2}) == double2{2.0, 1.0}));

    // Conversion round-trip
    auto f2 = ToFloat2(double2{1.0, 2.0});
    assert(f2.x == 1.0F && f2.y == 2.0F);
    auto d2 = ToDouble2(f2);
    assert(d2.x == 1.0 && d2.y == 2.0);

    return 0;
}
