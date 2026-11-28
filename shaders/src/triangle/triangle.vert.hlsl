#include "../common/duct_d3d12_clip_space.hlsli"

struct VertexInput {
#ifdef __spirv__
    [[vk::location(0)]]
#endif
    float3 position : POSITION0;
#ifdef __spirv__
    [[vk::location(1)]]
#endif
    float3 color : COLOR0;
};

struct VertexOutput {
    float4 position : SV_Position;
#ifdef __spirv__
    [[vk::location(0)]]
#endif
    float3 color : COLOR0;
};

VertexOutput main(VertexInput input) {
    VertexOutput output;
    output.position = DuctLogicalClipToNativeClip(float4(input.position, 1.0));
    output.color = input.color;
    return output;
}
