cbuffer ShadowUniforms : register(b0, space3) {
    float4x4 shadowMatrix[4];
    float4 splitDepth;
    float4 texelWorld;
    float4 depthRange;
    float4 viewForwardNear;
    float4 offsetsBlend;
    uint4 shadowFlags;
    float4 pcssParams;
};
Texture2D<float> uShadowMaps[4] : register(t1, space3);
SamplerState uShadowSamplers[4] : register(s1, space3);

Texture2D<float> uLocalShadowAtlas : register(t5, space3);
SamplerState uLocalShadowSampler : register(s5, space3);
StructuredBuffer<uint> uLocalShadowMetadata : register(t6, space3);

#define DUCT_SHADOW_FRAC frac
#define DUCT_SHADOW_UINT asuint

#ifdef DUCT_CLUSTERED_LIGHTS
#define DUCT_LOCAL_FLAGS shadowFlags
#define DUCT_LOCAL_WORD(i) uLocalShadowMetadata[i]
#define DUCT_LOCAL_DEPTH(uv) uLocalShadowAtlas.SampleLevel(uLocalShadowSampler, uv, 0.0)
#define DUCT_LOCAL_POPCOUNT countbits
#define DUCT_LOCAL_UINT asuint
#define DUCT_LOCAL_FLOAT_BITS asuint
#include "../common/local_shadows.inc"
#endif

float ReadCsmDepth(int cascade, float2 uv) {
    if (cascade == 0) return uShadowMaps[0].SampleLevel(uShadowSamplers[0], uv, 0.0);
    if (cascade == 1) return uShadowMaps[1].SampleLevel(uShadowSamplers[1], uv, 0.0);
    if (cascade == 2) return uShadowMaps[2].SampleLevel(uShadowSamplers[2], uv, 0.0);
    return uShadowMaps[3].SampleLevel(uShadowSamplers[3], uv, 0.0);
}

#define DUCT_CSM_ROW(c, r) shadowMatrix[c][r].xyz
#define DUCT_CSM_PROJECT(c, p) mul(shadowMatrix[c], p)
#define DUCT_CSM_OUTSIDE(p) (any(p < 0.0) || any(p > 1.0))
#define DUCT_CSM_LERP lerp
#define DUCT_CSM_CAMERA cameraPosition
#define DUCT_CSM_DEPTH ReadCsmDepth
#define DUCT_CSM_FLAGS shadowFlags
#define DUCT_CSM_PARAMS pcssParams
#define DUCT_CSM_TEXEL_WORLD texelWorld
#define DUCT_CSM_DEPTH_RANGE depthRange
#define DUCT_CSM_OFFSETS offsetsBlend
#define DUCT_CSM_VIEW viewForwardNear
#define DUCT_CSM_SPLIT splitDepth
#include "../common/csm_shadows.inc"
