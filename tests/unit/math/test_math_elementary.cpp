#include "engine/core/math/math.h"

#include <cmath>
#include <gtest/gtest.h>

namespace {

[[nodiscard]] bool AlmostEqual(float lhs, float rhs, float epsilon = 1.0e-5F) {
    return std::abs(lhs - rhs) <= epsilon;
}

[[nodiscard]] bool AlmostEqual(double lhs, double rhs, double epsilon = 1.0e-12) {
    return std::abs(lhs - rhs) <= epsilon;
}

void TestScalarExponentialAndLog() {
    using duct::math::Exp;
    using duct::math::Exp2;
    using duct::math::InvSqrt;
    using duct::math::Log;
    using duct::math::Log10;
    using duct::math::Log2;
    using duct::math::Pow;
    using duct::math::Sqrt;

    EXPECT_TRUE(AlmostEqual(Sqrt(9.0F), 3.0F));
    EXPECT_TRUE(AlmostEqual(Sqrt(16.0), 4.0));
    EXPECT_TRUE(AlmostEqual(InvSqrt(4.0F), 0.5F));
    EXPECT_TRUE(AlmostEqual(InvSqrt(25.0), 0.2));

    EXPECT_TRUE(AlmostEqual(Pow(2.0F, 3.0F), 8.0F));
    EXPECT_TRUE(AlmostEqual(Pow(9.0, 0.5), 3.0));
    EXPECT_TRUE(AlmostEqual(Exp(1.0F), static_cast<float>(std::exp(1.0))));
    EXPECT_TRUE(AlmostEqual(Exp(1.0), std::exp(1.0)));
    EXPECT_TRUE(AlmostEqual(Exp2(5.0F), 32.0F));
    EXPECT_TRUE(AlmostEqual(Exp2(10.0), 1024.0));

    EXPECT_TRUE(AlmostEqual(Log(static_cast<float>(std::exp(1.0))), 1.0F));
    EXPECT_TRUE(AlmostEqual(Log(std::exp(1.0)), 1.0));
    EXPECT_TRUE(AlmostEqual(Log2(8.0F), 3.0F));
    EXPECT_TRUE(AlmostEqual(Log2(16.0), 4.0));
    EXPECT_TRUE(AlmostEqual(Log10(1000.0F), 3.0F));
    EXPECT_TRUE(AlmostEqual(Log10(10000.0), 4.0));
}

void TestScalarDomainMirrorsCmath() {
    using duct::math::Log;
    using duct::math::Sqrt;

    EXPECT_TRUE(std::isnan(Sqrt(-1.0F)));
    EXPECT_TRUE(std::isnan(Sqrt(-1.0)));
    EXPECT_TRUE(std::isnan(Log(-1.0F)));
    EXPECT_TRUE(std::isnan(Log(-1.0)));
}

void TestScalarTrigonometryAndRounding() {
    using duct::math::Acos;
    using duct::math::Asin;
    using duct::math::Atan;
    using duct::math::Atan2;
    using duct::math::Ceil;
    using duct::math::Cos;
    using duct::math::Floor;
    using duct::math::FMod;
    using duct::math::Round;
    using duct::math::Sin;
    using duct::math::Tan;
    using duct::math::Trunc;

    EXPECT_TRUE(AlmostEqual(Sin(duct::math::kPi * 0.5F), 1.0F));
    EXPECT_TRUE(AlmostEqual(Cos(duct::math::kPi), -1.0F));
    EXPECT_TRUE(AlmostEqual(Tan(duct::math::kPi * 0.25F), 1.0F));
    EXPECT_TRUE(AlmostEqual(Asin(1.0F), duct::math::kPi * 0.5F));
    EXPECT_TRUE(AlmostEqual(Acos(-1.0F), duct::math::kPi));
    EXPECT_TRUE(AlmostEqual(Atan(1.0F), duct::math::kPi * 0.25F));
    EXPECT_TRUE(AlmostEqual(Atan2(1.0F, -1.0F), duct::math::kPi * 0.75F));

    EXPECT_TRUE(Floor(1.75F) == 1.0F);
    EXPECT_TRUE(Floor(-1.25F) == -2.0F);
    EXPECT_TRUE(Ceil(1.25) == 2.0);
    EXPECT_TRUE(Round(1.5F) == 2.0F);
    EXPECT_TRUE(Trunc(-1.75F) == -1.0F);
    EXPECT_TRUE(AlmostEqual(FMod(5.5F, 2.0F), 1.5F));
}

void TestFloatVectorElementary() {
    using duct::math::Cos;
    using duct::math::Exp2;
    using duct::math::float2;
    using duct::math::float3;
    using duct::math::float4;
    using duct::math::Log2;
    using duct::math::Pow;
    using duct::math::Sin;
    using duct::math::Sqrt;
    using duct::math::Tan;

    const float2 sqrt2 = Sqrt(float2{4.0F, 9.0F});
    EXPECT_TRUE((sqrt2 == float2{2.0F, 3.0F}));

    const float3 powScalar = Pow(float3{2.0F, 3.0F, 4.0F}, 2.0F);
    EXPECT_TRUE((powScalar == float3{4.0F, 9.0F, 16.0F}));

    const float4 powVector = Pow(float4{2.0F, 4.0F, 8.0F, 9.0F}, float4{3.0F, 0.5F, 1.0F, 0.5F});
    EXPECT_TRUE(duct::math::NearlyEqual(powVector, float4{8.0F, 2.0F, 8.0F, 3.0F}));

    EXPECT_TRUE((Exp2(float3{1.0F, 2.0F, 3.0F}) == float3{2.0F, 4.0F, 8.0F}));
    EXPECT_TRUE((Log2(float2{8.0F, 16.0F}) == float2{3.0F, 4.0F}));

    const float2 s = Sin(float2{0.0F, duct::math::kPi * 0.5F});
    const float2 c = Cos(float2{0.0F, duct::math::kPi});
    const float2 t = Tan(float2{0.0F, duct::math::kPi * 0.25F});
    EXPECT_TRUE(duct::math::NearlyEqual(s, float2{0.0F, 1.0F}));
    EXPECT_TRUE(duct::math::NearlyEqual(c, float2{1.0F, -1.0F}));
    EXPECT_TRUE(duct::math::NearlyEqual(t, float2{0.0F, 1.0F}));
}

void TestDoubleVectorElementary() {
    using duct::math::double2;
    using duct::math::double3;
    using duct::math::double4;
    using duct::math::Exp;
    using duct::math::Log;
    using duct::math::Log10;
    using duct::math::Pow;
    using duct::math::Sqrt;

    const double2 sqrt2 = Sqrt(double2{4.0, 9.0});
    EXPECT_TRUE((sqrt2 == double2{2.0, 3.0}));

    const double3 powScalar = Pow(double3{2.0, 3.0, 4.0}, 2.0);
    EXPECT_TRUE((powScalar == double3{4.0, 9.0, 16.0}));

    const double4 powVector = Pow(double4{2.0, 4.0, 8.0, 9.0}, double4{3.0, 0.5, 1.0, 0.5});
    EXPECT_TRUE(AlmostEqual(powVector.x, 8.0));
    EXPECT_TRUE(AlmostEqual(powVector.y, 2.0));
    EXPECT_TRUE(AlmostEqual(powVector.z, 8.0));
    EXPECT_TRUE(AlmostEqual(powVector.w, 3.0));

    const double2 exp2 = Exp(double2{0.0, 1.0});
    EXPECT_TRUE(AlmostEqual(exp2.x, 1.0));
    EXPECT_TRUE(AlmostEqual(exp2.y, std::exp(1.0)));

    const double2 log2 = Log(double2{1.0, std::exp(1.0)});
    EXPECT_TRUE(AlmostEqual(log2.x, 0.0));
    EXPECT_TRUE(AlmostEqual(log2.y, 1.0));

    const double3 log10 = Log10(double3{10.0, 100.0, 1000.0});
    EXPECT_TRUE(AlmostEqual(log10.x, 1.0));
    EXPECT_TRUE(AlmostEqual(log10.y, 2.0));
    EXPECT_TRUE(AlmostEqual(log10.z, 3.0));
}

} // namespace

TEST(MathElementary, CoversBehavior) {
    TestScalarExponentialAndLog();
    TestScalarDomainMirrorsCmath();
    TestScalarTrigonometryAndRounding();
    TestFloatVectorElementary();
    TestDoubleVectorElementary();
}
