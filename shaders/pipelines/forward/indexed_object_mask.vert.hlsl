#include "../../common/duct_d3d12_clip_space.hlsli"

cbuffer SelectionMeshPushConstants : register(b0, space0) {
    float4x4 viewProjection;
    float4x4 worldFromLocal;
};

struct VertexInput {
    float3 position : POSITION0;
};

float4 main(VertexInput input) : SV_Position {
    const float4 worldPosition = mul(worldFromLocal, float4(input.position, 1.0));
    return DuctLogicalClipToD3D12NativeClip(mul(viewProjection, worldPosition));
}
