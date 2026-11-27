#include "physical_sky_cube.hlsli"

#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> skyView : register(t0, space0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState skyViewSampler : register(s0, space0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= parameters.copyLayout.x)) return;
    const float2 uv = SkyUv(CubeRay(id), parameters.sunDirectionRoughness.xyz, kReferenceHeightKm);
    StoreCubePixel(id, skyView.SampleLevel(skyViewSampler, uv, 0).rgb * parameters.irradiance.rgb);
}
