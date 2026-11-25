#include "physical_sky_lut.hlsli"
#include "physical_sky_lookup.hlsli"

#ifdef __spirv__
[[vk::binding(1, 0), vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> outputLut : register(u1, space0);
groupshared float3 light[64];
groupshared float3 feedback[64];

[numthreads(64, 1, 1)]
void main(uint3 pixel : SV_GroupID, uint lane : SV_GroupIndex) {
    const float2 uv = pixel.xy / float2(kMultiSize - 1);
    const float h = uv.y * kAtmosphereKm;
    const float sunMu = uv.x * 2.0 - 1.0;
    const float3 sun = float3(sqrt(saturate(1.0 - sunMu * sunMu)), sunMu, 0.0);
    const AtmosLookup lookup = {0u};
    const AtmosIntegral integrated = AtmosIntegrate(ReadAtmosMedium(), lookup, h,
        AtmosMultipleDirection(lane), sun, 24, true);
    light[lane] = integrated.light;
    feedback[lane] = integrated.feedback;
    GroupMemoryBarrierWithGroupSync();
    for (uint span = 32; span != 0; span /= 2) {
        if (lane < span) {
            light[lane] += light[lane + span];
            feedback[lane] += feedback[lane + span];
        }
        GroupMemoryBarrierWithGroupSync();
    }
    if (lane == 0) outputLut[pixel.xy] = float4(light[0] / max(64.0 - feedback[0], 0.064), 0.0);
}
