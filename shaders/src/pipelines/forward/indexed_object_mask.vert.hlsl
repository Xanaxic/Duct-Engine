#include "../../common/duct_d3d12_clip_space.hlsli"

struct SelectionMeshPushConstantsData {
    float4x4 viewProjection;
    float4x4 worldFromLocal;
};

#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<SelectionMeshPushConstantsData> SelectionMeshPushConstants;
#else
ConstantBuffer<SelectionMeshPushConstantsData> SelectionMeshPushConstants : register(b0, space0);
#endif

struct VertexInput {
#ifdef __spirv__
[[vk::location(0)]]
#endif
    float3 position : POSITION0;
};

float4 main(VertexInput input) : SV_Position {
    const float4 worldPosition = mul(SelectionMeshPushConstants.worldFromLocal, float4(input.position, 1.0));
    return DuctLogicalClipToNativeClip(mul(SelectionMeshPushConstants.viewProjection, worldPosition));
}
