#include "../common/duct_d3d12_clip_space.hlsli"

struct WorldLinePushConstantsData {
    float4x4 viewProjection;
    float4 boundsMin;
    float4 boundsMax;
    float4 color;
    float4 viewport;
};

#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<WorldLinePushConstantsData> WorldLinePushConstants;
#else
ConstantBuffer<WorldLinePushConstantsData> WorldLinePushConstants : register(b0, space0);
#endif

#define DuctLerp lerp
#include "world_line.inc"

float4 main(uint vertex : SV_VertexID) : SV_Position {
    uint edge = vertex / 6;
    float3 corner = BoxCorner(edge);
    bool segment = WorldLinePushConstants.viewport.z != 0;
    float3 start = segment ? WorldLinePushConstants.boundsMin.xyz : lerp(WorldLinePushConstants.boundsMin.xyz, WorldLinePushConstants.boundsMax.xyz, corner);
    float3 end = segment ? WorldLinePushConstants.boundsMax.xyz :
                           lerp(WorldLinePushConstants.boundsMin.xyz, WorldLinePushConstants.boundsMax.xyz, corner + BoxEdgeAxis(edge));
    float4 a = mul(WorldLinePushConstants.viewProjection, float4(start, 1));
    float4 b = mul(WorldLinePushConstants.viewProjection, float4(end, 1));
    return DuctLogicalClipToNativeClip(
        WorldLinePosition(a, b, vertex % 6, WorldLinePushConstants.viewport.xy, WorldLinePushConstants.boundsMin.w));
}
