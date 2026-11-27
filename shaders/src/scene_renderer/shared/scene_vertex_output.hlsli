// Keep this signature prefix identical for the main and depth-normal pixel shaders.
struct VertexOutput {
#ifdef DUCT_SCENE_VERTEX_STAGE
    precise float4 position : SV_Position;
#else
    float4 position : SV_Position;
#endif
#ifdef __spirv__
    [[vk::location(0)]]
#endif
    float3 worldPosition : TEXCOORD0;
#ifdef __spirv__
    [[vk::location(1)]]
#endif
    float3 worldNormal : TEXCOORD1;
#ifdef __spirv__
    [[vk::location(2)]]
#endif
    float2 uv : TEXCOORD2;
#ifdef __spirv__
    [[vk::location(3)]]
#endif
    float3 worldTangent : TEXCOORD3;
#ifdef __spirv__
    [[vk::location(4)]]
#endif
    float3 worldBitangent : TEXCOORD4;
#ifdef __spirv__
    [[vk::location(5)]]
#endif
    float2 uv1 : TEXCOORD5;
#ifdef __spirv__
    [[vk::location(6)]]
#endif
    float4 color : COLOR0;
#ifdef DUCT_LIGHTMAP
#ifdef __spirv__
    [[vk::location(7)]]
#endif
    float2 lightmapUv : TEXCOORD6;
#ifdef __spirv__
    [[vk::location(8)]]
#endif
    nointerpolation uint4 lightmapPageGrid : TEXCOORD7;
#endif
#ifdef DUCT_INDEXED_DEPTH_NORMAL
#ifdef __spirv__
    [[vk::location(9)]]
#endif
    nointerpolation uint materialSelector : TEXCOORD8;
#endif
};
