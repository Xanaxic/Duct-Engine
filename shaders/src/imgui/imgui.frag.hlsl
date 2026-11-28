// Dear ImGui fragment shader for the Duct RHI.

#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2D Texture : register(t0, space0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState uiSampler : register(s0, space0);

struct PixelInput {
    float4 position : SV_Position;
#ifdef __spirv__
[[vk::location(0)]]
#endif
    float2 uv : TEXCOORD0;
#ifdef __spirv__
[[vk::location(1)]]
#endif
    float4 color : COLOR0;
};

float4 main(PixelInput input) : SV_Target0 {
    return input.color * Texture.Sample(uiSampler, input.uv);
}
