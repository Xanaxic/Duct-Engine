#include "../shared/material_uniforms.hlsli"
Texture2D albedoTexture : register(t1, space1);
SamplerState albedoSampler : register(s1, space1);
struct PixelInput {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float2 uv1 : TEXCOORD1;
    float alpha : TEXCOORD2;
    float planeDist : TEXCOORD3;
};
void main(PixelInput input) {
    float3 uv = float3(textureUvRows[0].w > 0.5 ? input.uv1 : input.uv, 1.0);
    float2 transformed = float2(dot(textureUvRows[0].xyz, uv), dot(textureUvRows[1].xyz, uv));
    const float alpha = albedoTexture.Sample(albedoSampler, transformed).a * baseColorFactor.a * input.alpha;
    if (input.planeDist <= 0.0) discard;
    clip(alpha - alphaParams.x);
}
