#include "../../common/duct_d3d12_clip_space.hlsli"
cbuffer ShadowDepthPush : register(b0, space2) {
    float4x4 model;
    float4x4 shadowMatrix;
};
cbuffer ClipPlane : register(b0, space0) {
    float4 emitterPlane;
};
struct VertexInput {
    float3 position : POSITION;
#if defined(CLIPPED_SHADOW_MASK)
    float2 uv : TEXCOORD0;
    float2 uv1 : TEXCOORD1;
    float4 color : COLOR0;
#endif
};
struct VertexOutput {
    float4 position : SV_Position;
#if defined(CLIPPED_SHADOW_MASK)
    float2 uv : TEXCOORD0;
    float2 uv1 : TEXCOORD1;
    float alpha : TEXCOORD2;
#endif
    float planeDist : TEXCOORD3;
};
VertexOutput main(VertexInput input) {
    VertexOutput output;
    const float4 worldPos = mul(model, float4(input.position, 1.0));
    output.position = DuctLogicalClipToD3D12NativeClip(mul(shadowMatrix, worldPos));
    output.planeDist = dot(worldPos.xyz, emitterPlane.xyz) + emitterPlane.w;
#if defined(CLIPPED_SHADOW_MASK)
    output.uv = input.uv;
    output.uv1 = input.uv1;
    output.alpha = input.color.a;
#endif
    return output;
}
