// Dear ImGui vertex shader for the Duct RHI D3D12 backend.
//
// Register space 0 is the ImGui texture bind group. The first RHI push-constant
// range therefore maps to register space 1 on D3D12.

#include "../common/duct_d3d12_clip_space.hlsli"

cbuffer ImGuiPushConstants : register(b0, space1) {
    float2 scale;
    float2 translate;
};

struct VertexInput {
    float2 position : POSITION;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
};

struct VertexOutput {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
};

VertexOutput main(VertexInput input) {
    VertexOutput output;
    output.position =
        DuctLogicalClipToD3D12NativeClip(float4(input.position * scale + translate, 0.0, 1.0));
    output.uv = input.uv;
    output.color = input.color;
    return output;
}
