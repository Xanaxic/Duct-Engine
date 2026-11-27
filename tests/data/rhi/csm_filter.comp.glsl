
#version 450
#extension GL_GOOGLE_include_directive : require
layout(set = 0, binding = 0) uniform sampler2D mapDepth;
layout(set = 0, binding = 1) buffer Result { vec4 outputData[]; };
#define uint4 uvec4
#define float2 vec2
#define float4 vec4

#define DUCT_CSM_PARAMS float4(0.0, .25, 4.0, 0.0)
#define DUCT_CSM_GATHER(c, uv) textureGather(mapDepth, uv)
#define float3 vec3
#define uint2 uvec2
#define uint3 uvec3
#define int3 ivec3
#define DUCT_SHADOW_FRAC fract
#define DUCT_SHADOW_UINT(v) uvec3(v)
#define DUCT_CSM_FLAGS uint4(1u, 0u, 0u, 0u)
#define DUCT_CSM_CAMERA float3(0, 0, 0)
#define DUCT_CSM_VIEW float4(0, 0, 1, 0)
#define DUCT_CSM_SPLIT float4(10, 20, 30, 40)
#define DUCT_CSM_TEXEL_WORLD float4(1, 1, 1, 1)
#define DUCT_CSM_DEPTH_RANGE float4(1, 1, 1, 1)
#define DUCT_CSM_OFFSETS float4(.001, 1, .15, .1)
// When cascade 2 is selected, one world unit is one texel and light travels along -Z.
#define DUCT_CSM_PROJECT(c, p) ((c) == 2 \
    ? float4((p).xy * .5 - 1.0, -(p).z, 1.0) \
    : float4((c) == 0 ? -.75 : .25, -.75, .5, 1))
#define DUCT_CSM_ROW(c, r) ((r) == 0 ? float3(1, 0, 0) : float3(0, 1, 0))
#define DUCT_CSM_OUTSIDE(coord) false
#define DUCT_CSM_LERP mix
#include "../../../shaders/src/common/csm_shadows.inc"

float BlendVisibility(float z) {
    const float3 normal = float3(0, 0, 1);
    return SampleShadowCSM(float3(0, 0, z), normal, normal, float2(.5, .5));
}

layout(local_size_x = 1) in;
void main() {
    const float2 center = float2(1.75, 1.25);
    outputData[0] = CsmGatherFootprint(0, center, center, .5, float2(0.0)).depth;
    outputData[1] = float4(
        CsmBilinearCompare(0, center, center, .5, float2(0.0), 0),
        CsmBilinearCompare(0, float2(1.625, .75), center, .5, float2(0.0), 0),
        CsmBilinearCompare(0, float2(-.4, -.7), center, .5, float2(0.0), 0),
        CsmBilinearCompare(0, float2(4.4, 4.2), center, .5, float2(0.0), 0));
    const float2 slope = float2(.125, .25);
    const float2 receiver = float2(.83, 2.71);
    const float reference = .125 + dot(slope, receiver - float2(.5, 2.5));
    outputData[2] = float4(
        CsmBilinearCompare(0, receiver, receiver, reference, slope, .00001),
        CsmBilinearCompare(0, receiver, receiver, reference, float2(0.0), .00001),
        CsmBilinearCompare(0, receiver, receiver, reference + .0078125, slope, .00001),
        CsmBilinearCompare(0, float2(4.4, 4.2), center, 1.125, float2(0.0), 0));
    outputData[3] = float4(BlendVisibility(8.5), BlendVisibility(9.25),
                           BlendVisibility(10), BlendVisibility(10.0009765625));
    // At N.L=.6 the old normal offset moves a .6 reference in front of the .125 blocker.
    outputData[4] = float4(
        SampleCsmCascade(2, float3(.5, 2.5, -.6), float3(.8, 0, .6), .6, 0),
        SampleCsmCascade(2, float3(.5, 2.5, -.125), float3(0, 0, 1), 1, 0), 0, 0);
}
