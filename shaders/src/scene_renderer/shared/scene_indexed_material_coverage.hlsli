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

bool IndexedMaterialAlphaRejected(uint selector, float2 uv0, float2 uv1, float vertexAlpha) {
    const GpuMaterial material = MaterialRecords[selector & 0x7fffffffu];
    const float3 uv = float3(material.uvRows[0].w > 0.5 ? uv1 : uv0, 1.0);
    const float2 transformed = float2(dot(material.uvRows[0].xyz, uv),
                                     dot(material.uvRows[1].xyz, uv));
    const float2 gradX = ddx(transformed);
    const float2 gradY = ddy(transformed);
    const uint textureIndex = NonUniformResourceIndex(material.textures0123.x);
    const uint samplerIndex =
        NonUniformResourceIndex(material.texture4Samplers012.y + 128u * (selector >> 31u));
    const float alpha = MaterialTextures[textureIndex].SampleGrad(MaterialSamplers[samplerIndex],
                                                                 transformed, gradX, gradY).a *
                        material.baseColorFactor.a * vertexAlpha;
    return alpha < material.alphaParams.x;
}
