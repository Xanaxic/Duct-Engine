#ifdef __spirv__
[[vk::binding(0, 3)]]
#endif
cbuffer ShadowUniforms : register(b0, space3) {
    float4x4 shadowMatrix[4];
    float4 splitDepth;
    float4 texelWorld;
    float4 depthRange;
    float4 viewForwardNear;
    float4 offsetsBlend;
    uint4 shadowFlags;
    float4 pcssParams;
    float4x4 refractedShadowMatrix[2];
    // Still-water height, mapped underwater path (m), RMS wave slope √(2σ²), map present.
    float4 underwaterSun;
};
#ifdef __spirv__
// Pinned DXC rejects vk::combinedImageSampler on resource arrays. Emit the same
// OpTypeArray(OpTypeSampledImage, 4) and OpImageGather directly for Vulkan.
using SpirvZero = vk::Literal<vk::integral_constant<uint, 0> >;
using SpirvOne = vk::Literal<vk::integral_constant<uint, 1> >;
// OpTypeImage (25): float, 2D (1), non-dref, non-arrayed, single-sample,
// sampled (1), unknown format. OpTypeSampledImage is 27.
using ShadowImage = vk::SpirvOpaqueType<25, float, SpirvOne, SpirvZero, SpirvZero,
                                       SpirvZero, SpirvOne, SpirvZero>;
using ShadowCombined = vk::SpirvOpaqueType<27, ShadowImage>;
[[vk::binding(1, 3), vk::ext_storage_class(0)]] // UniformConstant (0).
ShadowCombined uShadowMaps[4];
[[vk::ext_instruction(96)]] // OpImageGather; component 0 is red.
float4 ShadowGather(ShadowCombined texelSource, float2 uv, uint component);
#else
Texture2D<float> uShadowMaps[4] : register(t1, space3);
SamplerState uShadowSamplers[4] : register(s1, space3);
#endif

#ifdef __spirv__
[[vk::binding(5, 3), vk::combinedImageSampler]]
#endif
Texture2D<float> uLocalShadowAtlas : register(t5, space3);
#ifdef __spirv__
[[vk::binding(5, 3), vk::combinedImageSampler]]
#endif
SamplerState uLocalShadowSampler : register(s5, space3);
#ifdef __spirv__
[[vk::binding(6, 3)]]
#endif
StructuredBuffer<uint> uLocalShadowMetadata : register(t6, space3);
#ifdef __spirv__
[[vk::binding(7, 3), vk::combinedImageSampler]]
#endif
Texture2D<float> uRefractedShadow : register(t7, space3);
#ifdef __spirv__
[[vk::binding(7, 3), vk::combinedImageSampler]]
#endif
SamplerState uRefractedShadowSampler : register(s7, space3);

#define DUCT_SHADOW_FRAC frac
#define DUCT_SHADOW_UINT asuint

#ifdef DUCT_CLUSTERED_LIGHTS
#define DUCT_LOCAL_FLAGS shadowFlags
#define DUCT_LOCAL_WORD(i) uLocalShadowMetadata[i]
#define DUCT_LOCAL_DEPTH(uv) uLocalShadowAtlas.SampleLevel(uLocalShadowSampler, uv, 0.0)
#define DUCT_LOCAL_POPCOUNT countbits
#define DUCT_LOCAL_UINT asuint
#define DUCT_LOCAL_FLOAT_BITS asuint
#include "../../common/local_shadows.inc"
#endif

float4 GatherCsmDepth(int cascade, float2 uv) {
#ifdef __spirv__
    if (cascade == 0) return ShadowGather(uShadowMaps[0], uv, 0u);
    if (cascade == 1) return ShadowGather(uShadowMaps[1], uv, 0u);
    if (cascade == 2) return ShadowGather(uShadowMaps[2], uv, 0u);
    return ShadowGather(uShadowMaps[3], uv, 0u);
#else
    if (cascade == 0) return uShadowMaps[0].GatherRed(uShadowSamplers[0], uv);
    if (cascade == 1) return uShadowMaps[1].GatherRed(uShadowSamplers[1], uv);
    if (cascade == 2) return uShadowMaps[2].GatherRed(uShadowSamplers[2], uv);
    return uShadowMaps[3].GatherRed(uShadowSamplers[3], uv);
#endif
}

#define DUCT_CSM_ROW(c, r) shadowMatrix[c][r].xyz
#define DUCT_CSM_PROJECT(c, p) mul(shadowMatrix[c], p)
#define DUCT_CSM_OUTSIDE(p) (any(p < 0.0) || any(p > 1.0))
#define DUCT_CSM_LERP lerp
#define DUCT_CSM_CAMERA cameraPosition
#define DUCT_CSM_GATHER GatherCsmDepth
#define DUCT_CSM_FLAGS shadowFlags
#define DUCT_CSM_PARAMS pcssParams
#define DUCT_CSM_TEXEL_WORLD texelWorld
#define DUCT_CSM_DEPTH_RANGE depthRange
#define DUCT_CSM_OFFSETS offsetsBlend
#define DUCT_CSM_VIEW viewForwardNear
#define DUCT_CSM_SPLIT splitDepth
#include "../../common/csm_shadows.inc"
#include "refracted_sun.hlsli"
