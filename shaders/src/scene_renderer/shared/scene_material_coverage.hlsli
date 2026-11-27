#include "material_uniforms.hlsli"

#ifdef __spirv__
[[vk::binding(1, 1), vk::combinedImageSampler]]
#endif
Texture2D albedoTexture : register(t1, space1);
#ifdef __spirv__
[[vk::binding(1, 1), vk::combinedImageSampler]]
#endif
SamplerState albedoSampler : register(s1, space1);

float2 MaterialUv(float2 uv0, float2 uv1, uint slot) {
    float3 uv = float3(textureUvRows[slot * 2].w > 0.5 ? uv1 : uv0, 1.0);
    return float2(dot(textureUvRows[slot * 2].xyz, uv),
                  dot(textureUvRows[slot * 2 + 1].xyz, uv));
}

float MaterialBaseAlpha(float textureAlpha, float vertexAlpha) {
    return textureAlpha * baseColorFactor.a * vertexAlpha;
}

bool MaterialAlphaRejected(float alpha) {
    return abs(alphaParams.y - 1.0) < 0.5 && alpha < alphaParams.x;
}
