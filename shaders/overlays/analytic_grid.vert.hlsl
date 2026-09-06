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
    float2 localXZ : TEXCOORD2;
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
    const float3 worldPos = float3(originExtent.x + corner.x * halfGridSize, originExtent.y,
                                   originExtent.z + corner.y * halfGridSize);

    VertexOutput output;
    output.position = DuctLogicalClipToD3D12NativeClip(mul(viewProjection, float4(worldPos, 1.0)));
    output.worldPos = worldPos;
    output.gridUV = worldPos.xz;
    output.localXZ = worldPos.xz - cameraPosition.xz;
    return output;
}
