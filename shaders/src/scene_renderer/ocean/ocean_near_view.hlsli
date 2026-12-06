#include "ocean_common.hlsli"
#include "ocean_draw.hlsli"
#include "ocean_patch.hlsli"
#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
ConstantBuffer<OceanDraw> ocean : register(b0, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
Texture2DArray<float4> displacement : register(t1, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
SamplerState displacementSampler : register(s1, space0);
struct NearView {
    float4 eyeAndPatchCount;
    float4 projectedXZ;
    float4 envelope;
};
#ifdef __spirv__
[[vk::binding(2, 0)]]
#endif
ConstantBuffer<NearView> nearView : register(b2, space0);
float OceanDistance(float2 rest) {
    return length(float3(rest-nearView.eyeAndPatchCount.xz,ocean.shading.w*(nearView.eyeAndPatchCount.y-ocean.optics.x)));
}
#include "ocean_patch_displacement.hlsli"
float3 NearPoint(float2 xy) {
    float4 h=mul(ocean.inverseVp,float4(xy/ocean.ssrExtent.xy*2-1,0,1));
    return h.xyz/h.w;
}
