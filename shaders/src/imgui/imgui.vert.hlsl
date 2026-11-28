// Dear ImGui vertex shader for the Duct RHI.
//
// Register space 0 is the ImGui texture bind group. The first RHI push-constant
// range therefore maps to register space 1 on D3D12.

#include "../common/duct_d3d12_clip_space.hlsli"

struct TransformData {
    float2 scale;
    float2 translate;
};

#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<TransformData> Transform;
#else
ConstantBuffer<TransformData> Transform : register(b0, space1);
#endif

struct VertexInput {
#ifdef __spirv__
[[vk::location(0)]]
#endif
    float2 position : POSITION;
#ifdef __spirv__
[[vk::location(1)]]
#endif
    float2 uv : TEXCOORD0;
#ifdef __spirv__
[[vk::location(2)]]
#endif
    float4 color : COLOR0;
};

struct VertexOutput {
    float4 position : SV_Position;
#ifdef __spirv__
[[vk::location(0)]]
#endif
    float2 uv : TEXCOORD0;
#ifdef __spirv__
[[vk::location(1)]]
#endif
    float4 color : COLOR0;
};

VertexOutput main(VertexInput input) {
    VertexOutput output;
    output.position =
        DuctLogicalClipToNativeClip(float4(input.position * Transform.scale + Transform.translate, 0.0, 1.0));
    output.uv = input.uv;
    output.color = input.color;
    return output;
}
