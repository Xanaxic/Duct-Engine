#include "../common/duct_d3d12_clip_space.hlsli"

cbuffer AnalyticGridPushConstants : register(b0, space3) {
    float4x4 viewProjection;
    float4 originExtent;
    float4 spacingFadeLine;
    uint4 packedColors;
};

struct VertexOutput {
    float4 position : SV_Position;
    float3 worldPosition : TEXCOORD0;
};

static const float2 kCorners[6] = {
    float2(-1.0, -1.0),
    float2(1.0, -1.0),
    float2(1.0, 1.0),
    float2(-1.0, -1.0),
    float2(1.0, 1.0),
    float2(-1.0, 1.0),
};

VertexOutput main(uint vertexId : SV_VertexID) {
    const float2 corner = kCorners[vertexId] * originExtent.w;
    const float3 worldPosition =
        float3(originExtent.x + corner.x, originExtent.y, originExtent.z + corner.y);

    VertexOutput output;
    output.position =
        DuctLogicalClipToD3D12NativeClip(mul(viewProjection, float4(worldPosition, 1.0)));
    output.worldPosition = worldPosition;
    return output;
}
