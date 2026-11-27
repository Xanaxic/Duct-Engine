// Keep this signature prefix identical for the main and depth-normal pixel shaders.
struct VertexOutput {
#ifdef DUCT_SCENE_VERTEX_STAGE
    precise float4 position : SV_Position;
#else
    float4 position : SV_Position;
#endif
    float3 worldPosition : TEXCOORD0;
    float3 worldNormal : TEXCOORD1;
    float2 uv : TEXCOORD2;
    float3 worldTangent : TEXCOORD3;
    float3 worldBitangent : TEXCOORD4;
    float2 uv1 : TEXCOORD5;
    float4 color : COLOR0;
#ifdef DUCT_LIGHTMAP
    float2 lightmapUv : TEXCOORD6;
    nointerpolation uint4 lightmapPageGrid : TEXCOORD7;
#endif
};
