#include "engine/core/math/swizzle.h"

#include <cassert>

int main() {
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
    assert((xx(v2) == float2{1, 1}));
    assert((xy(v2) == float2{1, 2}));
    assert((yx(v2) == float2{2, 1}));
    assert((yy(v2) == float2{2, 2}));
    assert((xxx(v2) == float3{1, 1, 1}));
    assert((xyy(v2) == float3{1, 2, 2}));
    assert((yxy(v2) == float3{2, 1, 2}));
    assert((xxxx(v2) == float4{1, 1, 1, 1}));
    assert((xyxy(v2) == float4{1, 2, 1, 2}));
    assert((yyxx(v2) == float4{2, 2, 1, 1}));

    float3 v3{1, 2, 3};
    assert((xy(v3) == float2{1, 2}));
    assert((zx(v3) == float2{3, 1}));
    assert((yz(v3) == float2{2, 3}));
    assert((xyz(v3) == float3{1, 2, 3}));
    assert((zyx(v3) == float3{3, 2, 1}));
    assert((xxx(v3) == float3{1, 1, 1}));
    assert((zzx(v3) == float3{3, 3, 1}));
    assert((xyzx(v3) == float4{1, 2, 3, 1}));
    assert((zzzz(v3) == float4{3, 3, 3, 3}));

    float4 v4{1, 2, 3, 4};
    assert((xy(v4) == float2{1, 2}));
    assert((wz(v4) == float2{4, 3}));
    assert((xyz(v4) == float3{1, 2, 3}));
    assert((wzy(v4) == float3{4, 3, 2}));
    assert((xyzw(v4) == float4{1, 2, 3, 4}));
    assert((wzyx(v4) == float4{4, 3, 2, 1}));
    assert((wwww(v4) == float4{4, 4, 4, 4}));

    return 0;
}
