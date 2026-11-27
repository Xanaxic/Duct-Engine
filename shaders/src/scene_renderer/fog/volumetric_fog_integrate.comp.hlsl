#include "volumetric_fog_uniforms.hlsli"

#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
Texture3D<float4> temporalSource : register(t1);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
SamplerState temporalSampler : register(s1);
#ifdef __spirv__
[[vk::binding(2, 0), vk::image_format("rgba16f")]]
#endif
RWTexture3D<float4> integratedFog : register(u2);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= gridHistory.xy)) return;
    float3 radiance = 0.0;
    float transmittance = 1.0;
    float end = 0.0;
    for (uint layer = 0; layer != gridHistory.z; ++layer) {
        float begin = end;
        end = FroxelBoundary(layer + 1u, currentEyeNear.w, distanceAnisotropyExtinction.x,
                             ambientScale.z);
        float distance = max(0.0, end - max(begin, ambientScale.y));
        float4 source = temporalSource.Load(int4(id.xy, layer, 0));
        float x = source.a * distance;
        float stepTransmittance = exp(-x);
        float weight = x < 1e-3 ? distance * (1.0 - 0.5 * x + x * x / 6.0)
                                : (1.0 - stepTransmittance) / source.a;
        radiance += transmittance * source.rgb * weight;
        transmittance *= stepTransmittance;
        integratedFog[uint3(id.xy, layer)] = float4(min(radiance, 65000.0), transmittance);
    }
}
