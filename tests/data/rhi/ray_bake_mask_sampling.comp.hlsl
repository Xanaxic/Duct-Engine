#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
RWStructuredBuffer<float4> output : register(u0, space0);
#include "../../../shaders/src/render_runtime/ray_bake_common.hlsli"

#define F(x) asuint(x##.0)
#define ROW_U(factor) uint4(F(1), 0, 0, asuint(factor))
#define ROW_V(cutoff) uint4(0, F(1), 0, asuint(cutoff))
#define PLANE(flags) uint4(4, 2, 2, flags)
#define CORNER(u, v, a) uint4(asuint(u), asuint(v), asuint(a), 0)

static const uint4 sceneData[56] = {
    uint4(0, 0, 0, 0), uint4(4, 8, 0, 0), uint4(0, 0, 0, 0), uint4(0, 0, 0, 44),
    uint4(0, 0, 0, 0), uint4(0, 0, 0, 20),
    uint4(0, 0, 0, 0), uint4(0, 0, 0, 23),
    uint4(0, 0, 0, 0), uint4(0, 0, 0, 26),
    uint4(0, 0, 0, 0), uint4(0, 0, 0, 29),
    uint4(0, 0, 0, 0), uint4(0, 0, 0, 32),
    uint4(0, 0, 0, 0), uint4(0, 0, 0, 35),
    uint4(0, 0, 0, 0), uint4(0, 0, 0, 38),
    uint4(0, 0, 0, 0), uint4(0, 0, 0, 41),
    ROW_U(1.0), ROW_V(.5), PLANE(0), // Repeat / nearest
    ROW_U(1.0), ROW_V(.5), PLANE(DUCT_RAY_MASK_WRAP_CLAMP),
    ROW_U(1.0), ROW_V(.5), PLANE(DUCT_RAY_MASK_WRAP_MIRROR),
    uint4(0, asuint(-.5), F(1), F(1)), uint4(F(2), 0, asuint(.25), asuint(.75)), PLANE(0),
    ROW_U(1.0), ROW_V(.4), PLANE(0),
    ROW_U(1.0), ROW_V(.4), PLANE(DUCT_RAY_MASK_LINEAR_BIT),
    ROW_U(1.0), ROW_V(.2), PLANE(DUCT_RAY_MASK_LINEAR_BIT),
    ROW_U(.5), ROW_V(.25), uint4(0, 0, 0, 0),
    CORNER(1.75, .25, 1.0), CORNER(-.25, .25, 1.0), CORNER(-.75, .25, 1.0),
    CORNER(.25, .75, 1.0), CORNER(.5, .25, 1.0), CORNER(0.0, .25, 1.0),
    CORNER(0.0, 0.0, .25), CORNER(0.0, 0.0, .75), CORNER(0.0, 0.0, .75),
    CORNER(1.75, .25, 1.0), CORNER(.25, .25, 1.0), CORNER(.25, .25, 1.0)
};
#include "../../../shaders/src/render_runtime/ray_bake_mask.hlsli"

[numthreads(1, 1, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    static const uint2 tests[10] = {
        uint2(0, 0), uint2(1, 1), uint2(2, 2), uint2(2, 9), uint2(3, 3),
        uint2(4, 4), uint2(5, 4), uint2(6, 5), uint2(7, 6), uint2(7, 6)
    };
    float3 weights = float3(1, 0, 0);
    if (id.x == 8) weights = float3(.5, .25, .25);
    if (id.x == 9) weights = float3(.75, .125, .125);
    output[id.x] = float4(EvaluateMaskCoverage(tests[id.x].x, tests[id.x].y, weights), 0, 0, 0);
}
