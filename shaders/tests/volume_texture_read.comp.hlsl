#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture3D<float4> volumeSource : register(t0, space0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState volumeSampler : register(s0, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::image_format("r32f")]]
#endif
RWTexture2D<float> pixels : register(u1, space0);

[numthreads(1, 1, 1)]
void main(uint x : SV_DispatchThreadID) {
    float value;
    if (x < 4)
        value = volumeSource.Load(int4(2, 1, x + 1, 0)).x;
    else if (x < 7)
        value = volumeSource.SampleLevel(volumeSampler, float3(2.5 / 17, 1.5 / 9, (x - 2) / 5.0), 0).x;
    else
        value = volumeSource.Load(int4(7, 3, x - 7, 1)).x;
    pixels[uint2(x, 0)] = value;
}
