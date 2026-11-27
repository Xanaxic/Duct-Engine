#ifdef DUCT_DEPTH_NORMAL_MASK
#define DUCT_INDEXED_DEPTH_NORMAL
#endif
#include "../shared/scene_vertex_output.hlsli"
#define DUCT_VIEW_NORMAL_HLSL
#include "../shared/scene_view_normal.inc"

#ifdef DUCT_DEPTH_NORMAL_MASK
#include "../shared/scene_indexed_material_coverage.hlsli"
#endif

#ifdef __spirv__
struct ViewNormalDraw {
    [[vk::offset(64)]] float4 viewRowX;
    [[vk::offset(80)]] float4 viewRowY;
    [[vk::offset(96)]] float4 viewRowZ;
};
[[vk::push_constant]] ConstantBuffer<ViewNormalDraw> ViewNormalTransform;
#else
#ifdef DUCT_CSM
cbuffer ViewNormalTransform : register(b0, space5) {
#else
cbuffer ViewNormalTransform : register(b0, space4) {
#endif
    float4 viewRowX;
    float4 viewRowY;
    float4 viewRowZ;
};
#endif

float4 main(VertexOutput input, bool frontFace : SV_IsFrontFace) : SV_Target0 {
#ifdef DUCT_DEPTH_NORMAL_MASK
    if (IndexedMaterialAlphaRejected(input.materialSelector, input.uv, input.uv1, input.color.a))
        discard;
#endif
#ifdef __spirv__
    const float4 viewRowX = ViewNormalTransform.viewRowX;
    const float4 viewRowY = ViewNormalTransform.viewRowY;
    const float4 viewRowZ = ViewNormalTransform.viewRowZ;
#endif
    float3 worldN = frontFace ? input.worldNormal : -input.worldNormal;
    float3 n = normalize(float3(dot(viewRowX.xyz, worldN), dot(viewRowY.xyz, worldN),
                                dot(viewRowZ.xyz, worldN)));
    return EncodeSceneViewNormal(n);
}
