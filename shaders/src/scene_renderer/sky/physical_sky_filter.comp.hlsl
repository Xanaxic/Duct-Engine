#include "physical_sky_cube.hlsli"

#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
TextureCube<float4> rawSky : register(t0, space0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState rawSkySampler : register(s0, space0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= parameters.copyLayout.x)) return;
    const float3 n = CubeRay(id);
    const float3 tangent = normalize(cross(abs(n.y) > 0.99 ? float3(1, 0, 0) : float3(0, 1, 0), n));
    const float3 bitangent = cross(n, tangent);
    const float roughness = parameters.sunDirectionRoughness.w;
    const bool diffuse = roughness < 0.0;
    const float a2 = roughness * roughness * roughness * roughness;
    float3 sum = 0.0;
    float weight = 0.0;
    for (uint i = 0; i < 64; ++i) {
        const float x = (i + 0.5) / 64.0;
        const float phi = reversebits(i) * (2.0 * kAtmospherePi / 4294967296.0);
        const float cosTheta = sqrt(diffuse ? 1.0 - x : (1.0 - x) / (1.0 + (a2 - 1.0) * x));
        const float sinTheta = sqrt(saturate(1.0 - cosTheta * cosTheta));
        const float3 v = (cos(phi) * tangent + sin(phi) * bitangent) * sinTheta + n * cosTheta;
        const float3 l = diffuse ? v : 2.0 * cosTheta * v - n;
        const float w = diffuse ? 1.0 : saturate(dot(n, l));
        sum += rawSky.SampleLevel(rawSkySampler, l, 0).rgb * w;
        weight += w;
    }
    StoreCubePixel(id, sum * (diffuse ? kAtmospherePi : 1.0) / max(weight, 1.0e-6));
}
