#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> sourceTexture : register(t0, space0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState sourceSampler : register(s0, space0);

struct PixelInput {
    float4 position : SV_Position;
#ifdef __spirv__
    [[vk::location(0)]]
#endif
    float2 uv : TEXCOORD0;
};

float4 main(PixelInput input) : SV_Target0 {
    return sourceTexture.Sample(sourceSampler, input.uv);
}
