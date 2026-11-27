#include "../common/duct_d3d12_clip_space.hlsli"

cbuffer AnalyticGridPushConstants : register(b0, space0) {
    float4x4 viewProjection;
    float4 originExtent;
    float4 spacingFadeLine;
    uint4 packedColors;
    float4 cameraPosition;
};

struct VertexOutput {
    float4 position : SV_Position;
    float3 worldPos : TEXCOORD0;
    float2 gridUV : TEXCOORD1;
    float2 localPlane : TEXCOORD2;
};

static const float2 kVertices[6] = {
    float2(-1.0, -1.0),
    float2(1.0, -1.0),
    float2(1.0, 1.0),
    float2(1.0, 1.0),
    float2(-1.0, 1.0),
    float2(-1.0, -1.0),
};

VertexOutput main(uint vertexId : SV_VertexID) {
    const float2 corner = kVertices[vertexId];
    const float halfGridSize = originExtent.w;
    const int plane = int(cameraPosition.w);
    const float2 offset = corner * halfGridSize;
    const float3 worldPos = originExtent.xyz + (plane == 0 ? float3(offset.x, 0.0, offset.y) :
        plane == 1 ? float3(offset.x, offset.y, 0.0) : float3(0.0, offset.y, offset.x));
    const float2 gridUV = plane == 0 ? worldPos.xz : plane == 1 ? worldPos.xy : worldPos.zy;
    const float2 cameraUV = plane == 0 ? cameraPosition.xz :
        plane == 1 ? cameraPosition.xy : cameraPosition.zy;

    VertexOutput output;
    output.position = DuctLogicalClipToD3D12NativeClip(mul(viewProjection, float4(worldPos, 1.0)));
    output.worldPos = worldPos;
    output.gridUV = gridUV;
    output.localPlane = gridUV - cameraUV;
    return output;
}
