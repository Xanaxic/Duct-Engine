#include "../../common/duct_d3d12_clip_space.hlsli"

struct ShadowDepthConstants {
    float4x4 model;
    float4x4 shadowMatrix;
};

#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<ShadowDepthConstants> ShadowDepthPush;
#else
ConstantBuffer<ShadowDepthConstants> ShadowDepthPush : register(b0, space2);
#endif

#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
cbuffer ClipPlane : register(b0, space0) {
    float4 emitterPlane;
};

struct VertexInput {
#ifdef __spirv__
    [[vk::location(0)]]
#endif
    float3 position : POSITION;
#ifdef CLIPPED_SHADOW_MASK
#ifdef __spirv__
    [[vk::location(1)]]
#endif
    float2 uv : TEXCOORD0;
#ifdef __spirv__
    [[vk::location(2)]]
#endif
    float2 uv1 : TEXCOORD1;
#ifdef __spirv__
    [[vk::location(3)]]
#endif
    float4 color : COLOR0;
#ifdef __spirv__
    [[vk::location(4)]]
#endif
    uint materialSelector : TEXCOORD3;
#endif
};

struct VertexOutput {
    float4 position : SV_Position;
#ifdef CLIPPED_SHADOW_MASK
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
#endif
#ifdef __spirv__
    [[vk::location(3)]]
#endif
    float planeDist : TEXCOORD3;
#ifdef CLIPPED_SHADOW_MASK
#ifdef __spirv__
    [[vk::location(9)]]
#endif
    nointerpolation uint materialSelector : TEXCOORD8;
#endif
};

VertexOutput main(VertexInput input) {
    VertexOutput output;
    const float4 worldPos = mul(ShadowDepthPush.model, float4(input.position, 1.0));
    const float4 logicalClip = mul(ShadowDepthPush.shadowMatrix, worldPos);
#ifdef __spirv__
    output.position = logicalClip;
#else
    output.position = DuctLogicalClipToD3D12NativeClip(logicalClip);
#endif
    output.planeDist = dot(worldPos.xyz, emitterPlane.xyz) + emitterPlane.w;
#ifdef CLIPPED_SHADOW_MASK
    output.uv = input.uv;
    output.uv1 = input.uv1;
    output.alpha = input.color.a;
    output.materialSelector = input.materialSelector;
#endif
    return output;
}
