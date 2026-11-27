#include "../shared/scene_vertex_output.hlsli"
#define DUCT_VIEW_NORMAL_HLSL
#include "../shared/scene_view_normal.inc"

#ifdef DUCT_DEPTH_NORMAL_MASK
#include "../shared/scene_material_coverage.hlsli"
#endif

#ifdef DUCT_CSM
cbuffer ViewNormalTransform : register(b0, space5) {
#else
cbuffer ViewNormalTransform : register(b0, space4) {
#endif
    float4 viewRowX;
    float4 viewRowY;
    float4 viewRowZ;
};

float4 main(VertexOutput input, bool frontFace : SV_IsFrontFace) : SV_Target0 {
#ifdef DUCT_DEPTH_NORMAL_MASK
    float alpha = MaterialBaseAlpha(
        albedoTexture.Sample(albedoSampler, MaterialUv(input.uv, input.uv1, 0)).a, input.color.a);
    if (MaterialAlphaRejected(alpha))
        discard;
#endif
    float3 worldN = frontFace ? input.worldNormal : -input.worldNormal;
    float3 n = normalize(float3(dot(viewRowX.xyz, worldN), dot(viewRowY.xyz, worldN),
                                dot(viewRowZ.xyz, worldN)));
    return EncodeSceneViewNormal(n);
}
