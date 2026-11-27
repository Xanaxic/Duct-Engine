#include "../../../shaders/src/common/duct_d3d12_clip_space.hlsli"

struct Output {
    float4 position : SV_Position;
#ifdef __spirv__
    [[vk::location(9)]]
#endif
    nointerpolation uint selector : TEXCOORD8;
};

struct Vertex {
#ifdef __spirv__
    [[vk::location(4)]]
#endif
    uint selector : TEXCOORD3;
};

Output main(Vertex interpolant, uint vertex : SV_VertexID, uint instance : SV_InstanceID) {
    float2 p;
    if (vertex < 3) {
        p = vertex == 1 ? float2(3, -1) : (vertex == 2 ? float2(-1, 3) : float2(-1, -1));
    } else {
        p = vertex == 4 ? float2(0.4, -0.8) :
            (vertex == 5 ? float2(0, 0.8) : float2(-0.4, -0.8));
        p.x += instance == 0 ? -0.5 : 0.5;
    }
    const float4 logicalClip = float4(p, 0, 1);
    Output output;
#ifdef __spirv__
    output.position = logicalClip;
#else
    output.position = DuctLogicalClipToD3D12NativeClip(logicalClip);
#endif
    output.selector = interpolant.selector;
    return output;
}
