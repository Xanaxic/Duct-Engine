#include "physical_sky_lut.hlsli"
#include "physical_sky_view.hlsli"
#define ATM_USE_MULTIPLE_LUT
#include "physical_sky_lookup.hlsli"

#ifdef __spirv__
[[vk::binding(2, 0), vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> outputLut : register(u2, space0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= kSkySize)) return;
    const float h = parameters.mediumHeight.z;
    const float sunMu = parameters.groundSun.w;
    const float3 sun = float3(sqrt(saturate(1.0 - sunMu * sunMu)), sunMu, 0.0);
    float3 ray = SkyRay(id.xy, h);
    // The duplicated horizon rows belong to opposite sides of the ground boundary.
    if (id.y == kSkyHemisphereRows - 1 || id.y == kSkyHemisphereRows) {
        ray.y = AtmosHorizon(h) + (id.y < kSkyHemisphereRows ? 1.0e-6 : -1.0e-6);
        ray = normalize(ray);
    }
    const AtmosLookup lookup = {0u};
    outputLut[id.xy] = float4(AtmosIntegrate(ReadAtmosMedium(), lookup, h, ray, sun, 32, false).light, 0.0);
}
