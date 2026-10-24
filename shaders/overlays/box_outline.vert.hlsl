#include "../common/duct_d3d12_clip_space.hlsli"

cbuffer BoxOutlinePushConstants : register(b0, space0) {
    float4x4 viewProjection;
    float4 boundsMin;
    float4 boundsMax;
    float4 color;
    float4 viewport;
};

#define DuctLerp lerp
#include "box_outline.inc"

float4 main(uint vertex : SV_VertexID) : SV_Position {
    uint edge = vertex / 6;
    float3 corner = BoxCorner(edge);
    float4 a = mul(viewProjection, float4(lerp(boundsMin.xyz, boundsMax.xyz, corner), 1));
    float4 b = mul(viewProjection, float4(lerp(boundsMin.xyz, boundsMax.xyz,
                                             corner + BoxEdgeAxis(edge)), 1));
    return DuctLogicalClipToD3D12NativeClip(
        BoxLinePosition(a, b, vertex % 6, viewport.xy, boundsMin.w));
}
