#include "ocean_common.hlsli"
#include "ocean_draw.hlsli"
#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
ConstantBuffer<OceanDraw> ocean : register(b0, space0);
#include "ocean_ssr_geometry.hlsli"
#define DUCT_VIEW_NORMAL_HLSL
#include "../shared/scene_view_normal.inc"
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> waterDepth : register(t1, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
SamplerState waterDepthSampler : register(s1, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> sceneDepth : register(t2, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
SamplerState sceneDepthSampler : register(s2, space0);
#ifdef __spirv__
[[vk::binding(3, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> sceneNormal : register(t3, space0);
#ifdef __spirv__
[[vk::binding(3, 0), vk::combinedImageSampler]]
#endif
SamplerState sceneNormalSampler : register(s3, space0);

float SolidDepth(int2 p) {
    return sceneDepth.Load(int3(clamp(p, 0, int2(ocean.ssrExtent.xy) - 1), 0));
}
bool SolidNormal(int2 p, out float3 n) {
    n = 0;
    if (ocean.interaction.w == 0 || !DecodeSceneViewNormal(sceneNormal.Load(int3(p, 0)), n)) return false;
    n = mul(n, (float3x3)ocean.view);
    return true;
}
