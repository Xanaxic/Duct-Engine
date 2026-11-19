#include "../common/duct_d3d12_clip_space.hlsli"

cbuffer WorldLinePushConstants : register(b0, space0) {
    float4x4 viewProjection;
    float4 boundsMin;
    float4 boundsMax;
    float4 color;
    float4 viewport;
};

#define DuctLerp lerp
#include "world_line.inc"

float4 main(uint vertex : SV_VertexID) : SV_Position {
    uint edge = vertex / 6;
    float3 corner = BoxCorner(edge);
    bool segment = viewport.z != 0;
    float3 start = segment ? boundsMin.xyz : lerp(boundsMin.xyz, boundsMax.xyz, corner);
    float3 end = segment ? boundsMax.xyz :
                           lerp(boundsMin.xyz, boundsMax.xyz, corner + BoxEdgeAxis(edge));
    float4 a = mul(viewProjection, float4(start, 1));
    float4 b = mul(viewProjection, float4(end, 1));
    return DuctLogicalClipToD3D12NativeClip(
        WorldLinePosition(a, b, vertex % 6, viewport.xy, boundsMin.w));
}
