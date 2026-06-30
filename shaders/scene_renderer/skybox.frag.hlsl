TextureCube environmentCubemap : register(t1, space2);
SamplerState environmentCubemapSampler : register(s1, space2);

float4 main(float3 direction : TEXCOORD0) : SV_Target0 {
    const float3 normalizedDirection = normalize(direction);
    const float3 color = environmentCubemap.Sample(environmentCubemapSampler, normalizedDirection).rgb;
    return float4(max(color, 0.0.xxx), 1.0);
}
