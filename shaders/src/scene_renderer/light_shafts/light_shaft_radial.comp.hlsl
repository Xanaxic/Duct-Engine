struct RadialParameters {
    uint4 extents;
    float4 sunUvScale;
    float4 kernel; // baseScale, initScale, stepDecay, weightNorm
};

#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<RadialParameters> parameters;
#else
ConstantBuffer<RadialParameters> parameters : register(b0, space1);
#endif

#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> shaftMask : register(t0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState maskSampler : register(s0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> shaftRadial : register(u1);

float4 SampleMask(float2 uv) {
    if (any(uv < 0.0) || any(uv >= 1.0))
        return 0.0;
    const float2 texel = uv * float2(parameters.extents.zw);
    // Remove the weight of each offscreen tap from the clamped hardware footprint.
    // In the last half texel, all surviving taps have the same edge coordinate.
    const float2 footprint =
        saturate(min(texel, float2(parameters.extents.zw) - texel) + 0.5);
    return shaftMask.SampleLevel(maskSampler, uv, 0) * (footprint.x * footprint.y);
}

#ifdef DUCT_SPLIT_VIEW
#include "light_shaft_waterline.hlsli"
#endif
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= parameters.extents.zw))
        return;
    const float2 sun = parameters.sunUvScale.xy;
    const float2 delta = (float2(id.xy) + 0.5) / float2(parameters.extents.zw) - sun;
    const float base = parameters.kernel.x;
    const float decay = parameters.kernel.z;
    float2 inward = delta * parameters.kernel.y;
    float2 outward = delta / parameters.kernel.y;
    float w = parameters.kernel.w;
    float influx = w * parameters.kernel.y * parameters.kernel.y;
    float4 redistributed = 0.0;
    // Neither channel may depend on the center mask: the other dispatch can sample
    // this intermediate value from a pixel of the opposite class.
#ifdef DUCT_SPLIT_VIEW
    float inOpen=1, outOpen=1;
#endif
    [loop] for (uint i = 0; i < 12; ++i) {
#ifdef DUCT_SPLIT_VIEW
        // Once a radial leg enters water it cannot re-emerge as an air donor.
        inOpen=min(inOpen,1-nearCoverage.SampleLevel(coverageSampler,sun+inward,0));
        outOpen=min(outOpen,1-nearCoverage.SampleLevel(coverageSampler,sun+outward,0));
        redistributed.rgb+=inOpen*influx*SampleMask(sun+inward).rgb;
        redistributed.a+=outOpen*w*SampleMask(sun+outward).a;
#else
        redistributed.rgb += influx * SampleMask(sun + inward).rgb;
        redistributed.a += w * SampleMask(sun + outward).a;
#endif
        inward *= base;
        outward *= rcp(base);
        influx *= decay * base * base;
        w *= decay;
    }
    shaftRadial[id.xy] = redistributed;
}
