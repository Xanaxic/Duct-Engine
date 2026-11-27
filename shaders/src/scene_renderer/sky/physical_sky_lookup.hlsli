#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> tauLut : register(t0, space0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState tauLutSampler : register(s0, space0);
#ifdef ATM_USE_MULTIPLE_LUT
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> multipleLut : register(t1, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
SamplerState multipleLutSampler : register(s1, space0);
#endif
struct AtmosLookup { uint unused; };

float3 AtmosReadTau(AtmosLookup lookup, float x, float y) {
    return tauLut.SampleLevel(tauLutSampler, (saturate(float2(x, y)) * (kTauSize - 1) + 0.5) / kTauSize, 0).rgb;
}

float3 AtmosReadMultiple(AtmosLookup lookup, float x, float y) {
#ifdef ATM_USE_MULTIPLE_LUT
    return multipleLut.SampleLevel(multipleLutSampler, (float2(x, y) * (kMultiSize - 1) + 0.5) / kMultiSize, 0).rgb;
#else
    return 0.0;
#endif
}

#include "../../../../engine/rendering/scene_renderer/physical_atmosphere_scatter.inl"
