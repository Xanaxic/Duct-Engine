#include "exposure_buffer.inc"
#include "tonemap_dither.hlsli"

#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> sceneColor : register(t0, space0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState sceneColorSampler : register(s0, space0);
#ifdef BLOOM_AUTO_EXPOSURE
#ifdef __spirv__
[[vk::binding(1, 0)]]
#endif
StructuredBuffer<uint> exposureData : register(t1, space0);
#endif
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> bloomColor : register(t2, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
SamplerState bloomSampler : register(s2, space0);

struct Parameters {
#ifdef BLOOM_AUTO_EXPOSURE
    uint applyDisplayTransform;
#else
    float exposure;
    uint applyDisplayTransform;
#endif
    float bloomScale;
};
#ifdef __spirv__
[[vk::push_constant]]
#endif
ConstantBuffer<Parameters> parameters : register(b0, space1);

float3 AcesFitted(float3 color) {
    return saturate((color * (2.51 * color + 0.03)) / (color * (2.43 * color + 0.59) + 0.14));
}

float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target0 {
    const float3 scene = sceneColor.Load(int3(int2(position.xy), 0)).rgb;
    if (parameters.applyDisplayTransform == 0)
        return float4(scene, 1.0);
#ifdef BLOOM_AUTO_EXPOSURE
    const float measured = asfloat(exposureData[kCurrentExposure]);
    const float exposure = IsFiniteBits(measured) && measured > 0.0 ? measured : 1.0;
#else
    const float exposure = parameters.exposure;
#endif
    const float3 finite = float3(IsFiniteBits(scene.r) ? scene.r : 0.0,
                                 IsFiniteBits(scene.g) ? scene.g : 0.0,
                                 IsFiniteBits(scene.b) ? scene.b : 0.0);
    const float3 bloom = max(bloomColor.Sample(bloomSampler, uv).rgb, 0.0);
    // Finite SceneColor can still overflow after exposure or in the ACES quadratic.
    const float3 hdr = clamp(finite * exposure, 0.0, 65000.0) + bloom * parameters.bloomScale;
    return float4(TonemapDither(AcesFitted(hdr), position.xy), 1.0);
}
