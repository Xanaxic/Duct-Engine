#include "../../common/duct_d3d12_clip_space.hlsli"
cbuffer ProbePreviewPush : register(b0, space2) {
    float4 centerRadius;
    float4 bounds;
    float4 options;
};
struct Output { float4 position : SV_Position; float2 ndc : TEXCOORD0; };
static const float2 corners[6] = {float2(0,0), float2(1,0), float2(1,1),
                                float2(1,1), float2(0,1), float2(0,0)};
Output main(uint vertex : SV_VertexID) {
    Output output;
    output.ndc = lerp(max(bounds.xy, -1.0.xx), min(bounds.zw, 1.0.xx), corners[vertex]);
    output.position = DuctLogicalClipToD3D12NativeClip(float4(output.ndc, 0, 1));
    return output;
}
