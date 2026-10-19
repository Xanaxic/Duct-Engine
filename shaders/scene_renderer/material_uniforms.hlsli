cbuffer MaterialUniforms : register(b0, space1) {
    float4 baseColorFactor;
    float4 emissiveAndNormalScale;
    float4 metallicRoughnessPadding;
    float4 alphaParams;
    float4 textureUvRows[10];
};
