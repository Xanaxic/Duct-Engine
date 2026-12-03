#include "ocean_common.hlsli"
#ifdef __spirv__
[[vk::push_constant]]
#endif
ConstantBuffer<OceanSimulation> simulation : register(b0, space1);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> spaceField : register(t0, space0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState pointSampler : register(s0, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::image_format("rg16f")]]
#endif
RWTexture2D<float2> capillarySlope : register(u1, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> capillaryMoments : register(u2, space0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= simulation.size)) return;
    const float checker = (id.x + id.y) % 2 == 0 ? 1.0 : -1.0;
    const float2 s = spaceField.Load(int3(id.xy, 0)).xy * checker;
    capillarySlope[id.xy] = s;
    capillaryMoments[id.xy] = float4(s.x * s.x, s.x * s.y, s.y * s.y, 0.0);
}
