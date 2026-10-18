cbuffer MaterialUniforms : register(b0, space1) {
    float4 baseColorFactor;
    float4 emissiveAndNormalScale;
    float4 metallicRoughnessPadding;
    float4 alphaParams;
    float4 textureUvRows[10];
};
Texture2D albedoTexture : register(t1, space1);
SamplerState albedoSampler : register(s1, space1);
struct PixelInput {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float2 uv1 : TEXCOORD1;
    float alpha : TEXCOORD2;
};
void main(PixelInput input) {
    float3 uv = float3(textureUvRows[0].w > 0.5 ? input.uv1 : input.uv, 1.0);
    float2 transformed = float2(dot(textureUvRows[0].xyz, uv), dot(textureUvRows[1].xyz, uv));
    clip(albedoTexture.Sample(albedoSampler, transformed).a * baseColorFactor.a * input.alpha - alphaParams.x);
}
