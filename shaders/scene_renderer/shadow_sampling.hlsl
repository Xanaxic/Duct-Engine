cbuffer ShadowUniforms : register(b0, space3) {
    float4x4 shadowMatrix[4];
    float4 splitDepth;
    float4 texelWorld;
    float4 depthRange;
    float4 viewForwardNear;
    float4 offsetsBlend;
    uint4 shadowFlags;
};
Texture2D<float> uShadowMaps[4] : register(t1, space3);
SamplerComparisonState uShadowSamplers[4] : register(s1, space3);

Texture2D<float> uLocalShadowAtlas : register(t5, space3);
SamplerState uLocalShadowSampler : register(s5, space3);
StructuredBuffer<uint> uLocalShadowMetadata : register(t6, space3);

#ifdef DUCT_CLUSTERED_LIGHTS
#define DUCT_LOCAL_FLAGS shadowFlags
#define DUCT_LOCAL_WORD(i) uLocalShadowMetadata[i]
#define DUCT_LOCAL_DEPTH(uv) uLocalShadowAtlas.SampleLevel(uLocalShadowSampler, uv, 0.0)
#define DUCT_LOCAL_POPCOUNT countbits
#define DUCT_LOCAL_FRAC frac
#define DUCT_LOCAL_UINT asuint
#define DUCT_LOCAL_FLOAT_BITS asuint
#include "../common/local_shadows.inc"
#endif

float CompareCascade(int cascade, float3 coordinate) {
    if (cascade == 0) return uShadowMaps[0].SampleCmpLevelZero(uShadowSamplers[0], coordinate.xy, coordinate.z);
    if (cascade == 1) return uShadowMaps[1].SampleCmpLevelZero(uShadowSamplers[1], coordinate.xy, coordinate.z);
    if (cascade == 2) return uShadowMaps[2].SampleCmpLevelZero(uShadowSamplers[2], coordinate.xy, coordinate.z);
    return uShadowMaps[3].SampleCmpLevelZero(uShadowSamplers[3], coordinate.xy, coordinate.z);
}
float SampleCascade(int cascade, float3 worldPosition, float3 geometricNormal, float cosine) {
    worldPosition += geometricNormal * (offsetsBlend.y * texelWorld[cascade] * (1.0 - cosine));
    float4 clip = mul(shadowMatrix[cascade], float4(worldPosition, 1.0));
    float3 coordinate = clip.xyz / clip.w;
    coordinate.xy = coordinate.xy * 0.5 + 0.5;
    if (any(coordinate < 0.0) || any(coordinate > 1.0)) return 1.0;
    coordinate.z -= offsetsBlend.x * texelWorld[cascade] / depthRange[cascade];
    return CompareCascade(cascade, coordinate);
}
float SampleShadowCSM(float3 worldPosition, float3 geometricNormal, float3 lightDirection) {
    if (shadowFlags.x == 0u) return 1.0;
    float depth = dot(worldPosition - cameraPosition.xyz, viewForwardNear.xyz);
    if (depth < viewForwardNear.w || depth > splitDepth.w) return 1.0;
    int cascade = depth <= splitDepth.x ? 0 : depth <= splitDepth.y ? 1 : depth <= splitDepth.z ? 2 : 3;
    float cosine = clamp(dot(geometricNormal, lightDirection), 0.0, 1.0);
    float shadow = SampleCascade(cascade, worldPosition, geometricNormal, cosine);
    if (cascade < 3) {
        float start = cascade == 0 ? viewForwardNear.w : splitDepth[cascade - 1];
        float end = splitDepth[cascade];
        float band = (end - start) * offsetsBlend.z;
        float weight = clamp((depth - (end - band)) / band, 0.0, 1.0);
        if (weight > 0.0) shadow = lerp(shadow, SampleCascade(cascade + 1, worldPosition, geometricNormal, cosine), weight);
    }
    float fadeWidth = offsetsBlend.w * (splitDepth.w > 0.0
        ? splitDepth.w : splitDepth.w - viewForwardNear.w);
    float fadeStart = splitDepth.w - fadeWidth;
    float fade = saturate((depth - fadeStart) / fadeWidth);
    return lerp(shadow, 1.0, fade);
}
