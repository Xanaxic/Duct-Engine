#include "engine/core/math/swizzle.h"

#include <gtest/gtest.h>

TEST(Swizzle, CoversBehavior) {
    using duct::math::float2;
    using duct::math::float3;
    using duct::math::float4;
    using duct::math::wwww;
    using duct::math::wz;
    using duct::math::wzy;
    using duct::math::wzyx;
    using duct::math::xx;
    using duct::math::xxx;
    using duct::math::xxxx;
    using duct::math::xy;
    using duct::math::xyx;
    using duct::math::xyxy;
    using duct::math::xyy;
    using duct::math::xyz;
    using duct::math::xyzw;
    using duct::math::xyzx;
    using duct::math::yx;
    using duct::math::yxy;
    using duct::math::yy;
    using duct::math::yyxx;
    using duct::math::yz;
    using duct::math::zx;
    using duct::math::zyx;
    using duct::math::zzx;
    using duct::math::zzzz;

    float2 v2{1, 2};
    EXPECT_TRUE((xx(v2) == float2{1, 1}));
    EXPECT_TRUE((xy(v2) == float2{1, 2}));
    EXPECT_TRUE((yx(v2) == float2{2, 1}));
    EXPECT_TRUE((yy(v2) == float2{2, 2}));
    EXPECT_TRUE((xxx(v2) == float3{1, 1, 1}));
    EXPECT_TRUE((xyy(v2) == float3{1, 2, 2}));
    EXPECT_TRUE((yxy(v2) == float3{2, 1, 2}));
    EXPECT_TRUE((xxxx(v2) == float4{1, 1, 1, 1}));
    EXPECT_TRUE((xyxy(v2) == float4{1, 2, 1, 2}));
    EXPECT_TRUE((yyxx(v2) == float4{2, 2, 1, 1}));

    float3 v3{1, 2, 3};
    EXPECT_TRUE((xy(v3) == float2{1, 2}));
    EXPECT_TRUE((zx(v3) == float2{3, 1}));
    EXPECT_TRUE((yz(v3) == float2{2, 3}));
    EXPECT_TRUE((xyz(v3) == float3{1, 2, 3}));
    EXPECT_TRUE((zyx(v3) == float3{3, 2, 1}));
    EXPECT_TRUE((xxx(v3) == float3{1, 1, 1}));
    EXPECT_TRUE((zzx(v3) == float3{3, 3, 1}));
    EXPECT_TRUE((xyzx(v3) == float4{1, 2, 3, 1}));
    EXPECT_TRUE((zzzz(v3) == float4{3, 3, 3, 3}));

    float4 v4{1, 2, 3, 4};
    EXPECT_TRUE((xy(v4) == float2{1, 2}));
    EXPECT_TRUE((wz(v4) == float2{4, 3}));
    EXPECT_TRUE((xyz(v4) == float3{1, 2, 3}));
    EXPECT_TRUE((wzy(v4) == float3{4, 3, 2}));
    EXPECT_TRUE((xyzw(v4) == float4{1, 2, 3, 4}));
    EXPECT_TRUE((wzyx(v4) == float4{4, 3, 2, 1}));
    EXPECT_TRUE((wwww(v4) == float4{4, 4, 4, 4}));
}
