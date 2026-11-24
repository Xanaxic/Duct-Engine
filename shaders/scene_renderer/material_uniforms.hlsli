#ifdef __spirv__
[[vk::binding(0, 1)]]
#endif
cbuffer MaterialUniforms : register(b0, space1) {
    float4 baseColorFactor;
    float4 emissiveAndNormalScale;
    float4 metallicRoughnessPadding; // metallic, roughness, occlusion strength, normal is BC5
    float4 alphaParams;
    float4 textureUvRows[10];
};
