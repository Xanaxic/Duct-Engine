#include "../shared/scene_indexed_material_coverage.hlsli"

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
#ifdef __spirv__
    [[vk::location(9)]]
#endif
    nointerpolation uint materialSelector : TEXCOORD8;
};

void main(PixelInput input) {
    const bool rejected =
        IndexedMaterialAlphaRejected(input.materialSelector, input.uv, input.uv1, input.alpha);
    if (input.planeDist <= 0.0 || rejected) discard;
}
