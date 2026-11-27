#include "storage_texture_fixture.inc"

#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> sourceTexture : register(t0, space0);

#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState sourceSampler : register(s0, space0);

#ifdef __spirv__
[[vk::binding(1, 0)]]
#endif
RWStructuredBuffer<float> values : register(u1, space0);

[numthreads(64, 1, 1)]
void main(uint index : SV_DispatchThreadID) {
    if (index >= 1364u) return;
    uint mip;
    float2 uv = MipUv(index, mip);
    values[index] = sourceTexture.SampleLevel(sourceSampler, uv, float(mip));
}
