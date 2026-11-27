#include "storage_texture_fixture.inc"

#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> sourceTexture : register(t0, space0);

#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState sourceSampler : register(s0, space0);

float main(float4 position : SV_Position) : SV_Target0 {
    uint index = uint(position.x) + 32u * uint(position.y);
    if (index >= 1364u) return 0.0;
    uint mip;
    float2 uv = MipUv(index, mip);
    return sourceTexture.SampleLevel(sourceSampler, uv, float(mip));
}
