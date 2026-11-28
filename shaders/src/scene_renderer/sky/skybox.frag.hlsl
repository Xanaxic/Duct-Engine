#ifdef __spirv__
[[vk::binding(1, 2), vk::combinedImageSampler]]
#endif
TextureCube environmentCubemap : register(t1, space2);
#ifdef __spirv__
[[vk::binding(1, 2), vk::combinedImageSampler]]
#endif
SamplerState environmentCubemapSampler : register(s1, space2);

struct PixelInput {
    float4 position : SV_Position;
#ifdef __spirv__
[[vk::location(0)]]
#endif
    float3 direction : TEXCOORD0;
};

float4 main(PixelInput input) : SV_Target0 {
    const float3 normalizedDirection = normalize(input.direction);
    const float3 color = environmentCubemap.Sample(environmentCubemapSampler, normalizedDirection).rgb;
    return float4(max(color, 0.0.xxx), 1.0);
}
