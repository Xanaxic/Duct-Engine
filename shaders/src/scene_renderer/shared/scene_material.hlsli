struct GpuMaterial {
    float4 baseColorFactor;
    float4 emissiveAndNormalScale;
    float4 metallicRoughnessPadding;
    float4 alphaParams;
    float4 uvRows[10];
    uint4 textures0123;
    uint4 texture4Samplers012;
    uint4 samplers34Padding;
};

#ifdef __spirv__
[[vk::binding(0, 1)]]
#endif
StructuredBuffer<GpuMaterial> MaterialRecords : register(t0, space1);
#ifdef __spirv__
[[vk::binding(1, 1)]]
#endif
Texture2D<float4> MaterialTextures[4096] : register(t1, space1);
#ifdef __spirv__
[[vk::binding(2, 1)]]
#endif
SamplerState MaterialSamplers[256] : register(s2, space1);

struct MaterialUvGradients {
    float2 uv0Dx;
    float2 uv0Dy;
    float2 uv1Dx;
    float2 uv1Dy;
};

MaterialUvGradients ComputeMaterialUvGradients(float2 uv0, float2 uv1) {
    MaterialUvGradients gradients;
    gradients.uv0Dx = ddx(uv0);
    gradients.uv0Dy = ddy(uv0);
    gradients.uv1Dx = ddx(uv1);
    gradients.uv1Dy = ddy(uv1);
    return gradients;
}

float4 SampleMaterial(GpuMaterial material, uint bank, uint slot, float2 uv0, float2 uv1,
                      MaterialUvGradients gradients) {
    const float4 x = material.uvRows[2u * slot];
    const float4 y = material.uvRows[2u * slot + 1u];
    const bool useUv1 = x.w > 0.5;
    const float3 uv = float3(useUv1 ? uv1 : uv0, 1.0);
    const float2 dx = useUv1 ? gradients.uv1Dx : gradients.uv0Dx;
    const float2 dy = useUv1 ? gradients.uv1Dy : gradients.uv0Dy;
    const float2 transformed = float2(dot(x.xyz, uv), dot(y.xyz, uv));
    const float2 gradX = float2(dot(x.xy, dx), dot(y.xy, dx));
    const float2 gradY = float2(dot(x.xy, dy), dot(y.xy, dy));
    const uint textureIndex = slot < 4u ? material.textures0123[slot]
                                        : material.texture4Samplers012.x;
    const uint samplerIndex = slot < 3u ? material.texture4Samplers012[slot + 1u]
                                        : material.samplers34Padding[slot - 3u];
    return MaterialTextures[NonUniformResourceIndex(textureIndex)].SampleGrad(
        MaterialSamplers[NonUniformResourceIndex(samplerIndex + 128u * bank)], transformed,
        gradX, gradY);
}

float MaterialBaseAlpha(GpuMaterial material, float sampledAlpha, float vertexAlpha) {
    return sampledAlpha * material.baseColorFactor.a * vertexAlpha;
}

bool MaterialAlphaRejected(GpuMaterial material, float alpha) {
    return abs(material.alphaParams.y - 1.0) < 0.5 && alpha < material.alphaParams.x;
}

bool IndexedMaterialAlphaRejected(uint selector, float2 uv0, float2 uv1, float vertexAlpha) {
    const MaterialUvGradients gradients = ComputeMaterialUvGradients(uv0, uv1);
    const GpuMaterial material = MaterialRecords[selector & 0x7fffffffu];
    const float alpha = SampleMaterial(material, selector >> 31u, 0u, uv0, uv1, gradients).a;
    return MaterialAlphaRejected(material, MaterialBaseAlpha(material, alpha, vertexAlpha));
}
