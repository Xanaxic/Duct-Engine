#include "../../common/duct_d3d12_clip_space.hlsli"
cbuffer ShadowDepthPush : register(b0, space2) {
    float4x4 model;
    float4x4 shadowMatrix;
};
struct VertexInput {
    float3 position : POSITION;
    float2 uv : TEXCOORD0;
    float2 uv1 : TEXCOORD1;
    float4 color : COLOR0;
};
struct VertexOutput {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float2 uv1 : TEXCOORD1;
    float alpha : TEXCOORD2;
};
VertexOutput main(VertexInput input) {
    VertexOutput output;
    output.position = DuctLogicalClipToD3D12NativeClip(mul(shadowMatrix, mul(model, float4(input.position, 1.0))));
    output.uv = input.uv;
    output.uv1 = input.uv1;
    output.alpha = input.color.a;
    return output;
}
