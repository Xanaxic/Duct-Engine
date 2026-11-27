#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> sourceColor : register(t0, space0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState linearClamp : register(s0, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> outputColor : register(u1, space0);

struct Parameters {
    float2 srcTexelSize;
    uint2 dstExtent;
#ifdef BLOOM_PREFILTER
    float threshold, softKnee;
#ifndef BLOOM_AUTO_EXPOSURE
    float exposure;
#endif
#endif
};
#ifdef __spirv__
[[vk::push_constant]]
#endif
ConstantBuffer<Parameters> parameters : register(b0, space1);

#ifdef BLOOM_PREFILTER
#include "exposure_buffer.inc"
#ifdef BLOOM_AUTO_EXPOSURE
#ifdef __spirv__
[[vk::binding(2, 0)]]
#endif
StructuredBuffer<uint> exposureData : register(t2, space0);
#endif

float Luminance(float3 c) {
    return dot(c, float3(0.2126, 0.7152, 0.0722));
}
#endif

float3 ReadTap(float2 uv) {
    float3 c = sourceColor.SampleLevel(linearClamp, uv, 0).rgb;
#ifdef BLOOM_PREFILTER
    c = float3(IsFiniteBits(c.r) ? c.r : 0.0, IsFiniteBits(c.g) ? c.g : 0.0,
               IsFiniteBits(c.b) ? c.b : 0.0);
#ifdef BLOOM_AUTO_EXPOSURE
    const float measured = asfloat(exposureData[kCurrentExposure]);
    const float exposure = IsFiniteBits(measured) && measured > 0.0 ? measured : 1.0;
#else
    const float exposure = parameters.exposure;
#endif
    c = clamp(c * exposure, 0.0, 65000.0);
    const float br = max(c.r, max(c.g, c.b));
    const float knee = parameters.threshold * parameters.softKnee;
    float soft = clamp(br - parameters.threshold + knee, 0.0, 2.0 * knee);
    soft = (soft * soft) / max(4.0 * knee, 1e-5);
    c *= max(soft, br - parameters.threshold) / max(br, 1e-5);
#endif
    return c;
}

#include "bloom_filter.hlsli"

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= parameters.dstExtent))
        return;
    const float2 uv = (float2(id.xy) + 0.5) / float2(parameters.dstExtent);
    outputColor[id.xy] = float4(DownsampleBloom(uv, parameters.srcTexelSize), 1.0);
}
