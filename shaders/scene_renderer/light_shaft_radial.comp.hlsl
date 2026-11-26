#include "light_shaft_parameters.hlsli"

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

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= parameters.extents.zw))
        return;
    const float4 center = shaftMask.Load(int3(id.xy, 0));
    const float2 sun = parameters.sunUvScale.xy;
    const float2 delta = (float2(id.xy) + 0.5) / float2(parameters.extents.zw) - sun;
    float4 redistributed = 0.0;
    // Zero donors and zero receivers cannot participate in the respective exchange.
    const bool receiver = center.a > 0.0;
    const bool donor = any(center.rgb > 0.0);
    [loop] for (uint i = 0; i < 12; ++i) {
        const float t = (float(i) + 0.5) / 12.0;
        const float a = 1.0 - 0.35 * t;
        const float w = (1.0 - 0.5 * t) / 9.0;
        if (receiver)
            redistributed.rgb += (w * a * a) * SampleMask(sun + a * delta).rgb;
        if (donor)
            redistributed.a += w * SampleMask(sun + delta / a).a;
    }
    shaftRadial[id.xy] = redistributed;
}
