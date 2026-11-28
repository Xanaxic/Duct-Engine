#include "../common/duct_d3d12_clip_space.hlsli"

struct VertexInput {
#ifdef __spirv__
    [[vk::location(0)]]
#endif
    float2 position : POSITION0;
#ifdef __spirv__
    [[vk::location(1)]]
#endif
    float2 uv : TEXCOORD0;
};

struct VertexOutput {
    float4 position : SV_Position;
#ifdef __spirv__
    [[vk::location(0)]]
#endif
    float2 uv : TEXCOORD0;
};

VertexOutput main(VertexInput input) {
    VertexOutput output;
    output.position = DuctLogicalClipToNativeClip(float4(input.position, 0.0, 1.0));
    output.uv = input.uv;
    return output;
}
