#include "../shared/scene_material_coverage.hlsli"

struct PixelInput {
#ifndef __spirv__
    float4 position : SV_Position;
#endif
#ifdef __spirv__
    [[vk::location(0)]]
#endif
    float2 uv : TEXCOORD0;
#ifdef __spirv__
    [[vk::location(1)]]
#endif
    float2 uv1 : TEXCOORD1;
#ifdef __spirv__
    [[vk::location(2)]]
#endif
    float alpha : TEXCOORD2;
#ifdef __spirv__
    [[vk::location(3)]]
#endif
    float planeDist : TEXCOORD3;
};

void main(PixelInput input) {
    const float2 uv = MaterialUv(input.uv, input.uv1, 0);
    const float alpha = MaterialBaseAlpha(albedoTexture.Sample(albedoSampler, uv).a, input.alpha);
    if (input.planeDist <= 0.0 || alpha < alphaParams.x) discard;
}
