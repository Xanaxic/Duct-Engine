#include "../../../shaders/src/common/duct_d3d12_clip_space.hlsli"
struct Output {
    float4 position : SV_Position;
#ifdef __spirv__
[[vk::location(0)]]
#endif
    float2 uv : TEXCOORD0;
};
Output main(uint id : SV_VertexID) {
    Output output;
    float2 position = float2((id << 1) & 2, id & 2);
    output.uv = position;
    output.position = DuctLogicalClipToNativeClip(float4(position * 2 - 1, 0, 1));
    return output;
}
