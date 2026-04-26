#include "engine/core/math/math.h"

#include <cassert>
#include <cmath>

namespace {

bool AlmostEqual(float lhs, float rhs, float epsilon = 1.0e-4F) {
    return std::abs(lhs - rhs) <= epsilon;
}

} // namespace

int main() {
    using duct::math::Color;

    const Color fromHex = Color::FromHex(0xFF8040CCU);
    assert(AlmostEqual(fromHex.r, 1.0F));
    assert(AlmostEqual(fromHex.g, 128.0F / 255.0F));
    assert(AlmostEqual(fromHex.b, 64.0F / 255.0F));
    assert(AlmostEqual(fromHex.a, 204.0F / 255.0F));

    const float srgbValue = 0.5F;
    const float linear = Color::SRGBToLinear(srgbValue);
    const float srgbRoundTrip = Color::LinearToSRGB(linear);
    assert(AlmostEqual(srgbValue, srgbRoundTrip, 1.0e-3F));

    const Color linearColor = Color::FromSRGB(0.25F, 0.5F, 0.75F, 0.6F);
    const Color srgbColor = linearColor.ToSRGB();
    assert(AlmostEqual(srgbColor.r, 0.25F, 1.0e-3F));
    assert(AlmostEqual(srgbColor.g, 0.5F, 1.0e-3F));
    assert(AlmostEqual(srgbColor.b, 0.75F, 1.0e-3F));
    assert(AlmostEqual(srgbColor.a, 0.6F));

    // Equality
    assert((Color{1.0F, 0.5F, 0.0F, 1.0F} == Color{1.0F, 0.5F, 0.0F, 1.0F}));
    assert((Color{1.0F, 0.5F, 0.0F, 1.0F} != Color{1.0F, 0.5F, 0.0F, 0.5F}));
    assert((!(Color{1.0F, 0.5F, 0.0F, 1.0F} != Color{1.0F, 0.5F, 0.0F, 1.0F})));

    return 0;
}
