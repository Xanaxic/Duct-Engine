#include "../common/duct_d3d12_clip_space.hlsli"

struct VertexOutput {
    float4 position : SV_Position;
#ifdef __spirv__
[[vk::location(0)]]
#endif
    float2 uv : TEXCOORD0;
};

VertexOutput main(uint vertexIndex : SV_VertexID) {
    const float2 positions[3] = {
        float2(-1.0, -1.0),
        float2(3.0, -1.0),
        float2(-1.0, 3.0),
    };
    const float2 position = positions[vertexIndex];
    VertexOutput output;
    output.position = DuctLogicalClipToNativeClip(float4(position, 0.0, 1.0));
    output.uv = position * 0.5 + 0.5;
    return output;
}
