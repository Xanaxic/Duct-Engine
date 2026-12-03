#include "ocean_common.hlsli"
#include "../../common/duct_d3d12_clip_space.hlsli"

struct HorizonVaryings {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

HorizonVaryings main(uint vertex : SV_VertexID) {
    const float2 corner = vertex == 0 ? float2(-1, -1) :
                          vertex == 1 ? float2(3, -1) : float2(-1, 3);
    HorizonVaryings output;
    output.position = DuctLogicalClipToNativeClip(float4(corner, kOceanHorizonDepth, 1.0));
    output.uv = corner * 0.5 + 0.5;
    return output;
}
