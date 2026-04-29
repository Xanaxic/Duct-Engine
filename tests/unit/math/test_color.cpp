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
    using duct::math::ExposureToMultiplier;
    using duct::math::float3;
    using duct::math::Luminance2020;
    using duct::math::Luminance709;
    using duct::math::RGBToXYZ;
    using duct::math::XYZToRGB;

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

    // Named constructors
    assert((Color::Red() == Color{1, 0, 0, 1}));
    assert((Color::Green() == Color{0, 1, 0, 1}));
    assert((Color::Blue() == Color{0, 0, 1, 1}));
    assert((Color::White() == Color{1, 1, 1, 1}));
    assert((Color::Black() == Color{0, 0, 0, 1}));
    assert((Color::Transparent() == Color{0, 0, 0, 0}));

    // HSV round-trip
    Color original{0.5F, 0.2F, 0.8F, 1.0F};
    float h = 0.0F;
    float s = 0.0F;
    float v = 0.0F;
    original.ToHSV(h, s, v);
    Color reconstructed = Color::FromHSV(h, s, v);
    assert(AlmostEqual(reconstructed.r, original.r, 0.01F));
    assert(AlmostEqual(reconstructed.g, original.g, 0.01F));
    assert(AlmostEqual(reconstructed.b, original.b, 0.01F));

    // Luminance (green > red > blue)
    float lumRed = Color::Red().Luminance();
    float lumGreen = Color::Green().Luminance();
    float lumBlue = Color::Blue().Luminance();
    assert(lumGreen > lumRed);
    assert(lumRed > lumBlue);

    assert(AlmostEqual(Luminance709(float3{1.0F, 0.0F, 0.0F}), 0.2126F));
    assert(AlmostEqual(Luminance709(float3{0.0F, 1.0F, 0.0F}), 0.7152F));
    assert(AlmostEqual(Luminance709(float3{0.0F, 0.0F, 1.0F}), 0.0722F));

    assert(AlmostEqual(Luminance2020(float3{1.0F, 0.0F, 0.0F}), 0.2627F));
    assert(AlmostEqual(Luminance2020(float3{0.0F, 1.0F, 0.0F}), 0.6780F));
    assert(AlmostEqual(Luminance2020(float3{0.0F, 0.0F, 1.0F}), 0.0593F));
    assert(Luminance2020(float3{0.0F, 1.0F, 0.0F}) > Luminance2020(float3{1.0F, 0.0F, 0.0F}));

    // Color operators
    Color added = Color{0.2F, 0.3F, 0.4F, 0.5F} + Color{0.1F, 0.1F, 0.1F, 0.1F};
    assert(AlmostEqual(added.r, 0.3F) && AlmostEqual(added.g, 0.4F));
    assert(AlmostEqual(added.b, 0.5F) && AlmostEqual(added.a, 0.6F));

    Color scaled = Color{0.2F, 0.4F, 0.6F, 1.0F} * 0.5F;
    assert(AlmostEqual(scaled.r, 0.1F) && AlmostEqual(scaled.g, 0.2F));
    assert(AlmostEqual(scaled.b, 0.3F) && AlmostEqual(scaled.a, 0.5F));

    // Tone mapping (range check)
    float mappedReinhard = Color::ToneMapReinhard(10.0F);
    assert(mappedReinhard > 0.0F && mappedReinhard <= 1.0F);
    float mappedACES = Color::ToneMapACES(10.0F);
    assert(mappedACES > 0.0F && mappedACES <= 1.0F);

    float3 rgb{0.25F, 0.5F, 0.75F};
    float3 xyz = RGBToXYZ(rgb);
    float3 rgbRoundTrip = XYZToRGB(xyz);
    assert(AlmostEqual(rgbRoundTrip.x, rgb.x, 1.0e-4F));
    assert(AlmostEqual(rgbRoundTrip.y, rgb.y, 1.0e-4F));
    assert(AlmostEqual(rgbRoundTrip.z, rgb.z, 1.0e-4F));
    assert(AlmostEqual(ExposureToMultiplier(0.0F), 1.0F));
    assert(AlmostEqual(ExposureToMultiplier(1.0F), 2.0F));
    assert(AlmostEqual(ExposureToMultiplier(-1.0F), 0.5F));

    return 0;
}
