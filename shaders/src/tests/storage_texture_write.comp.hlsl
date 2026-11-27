#ifdef __spirv__
[[vk::binding(0, 0), vk::image_format("r32f")]]
#endif
RWTexture2D<float> mip0 : register(u0, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::image_format("r32f")]]
#endif
RWTexture2D<float> mip1 : register(u1, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::image_format("r32f")]]
#endif
RWTexture2D<float> mip2 : register(u2, space0);
#ifdef __spirv__
[[vk::binding(3, 0), vk::image_format("r32f")]]
#endif
RWTexture2D<float> mip3 : register(u3, space0);
#ifdef __spirv__
[[vk::binding(4, 0), vk::image_format("r32f")]]
#endif
RWTexture2D<float> mip4 : register(u4, space0);

float Pattern(uint2 coord, uint mip) {
    return float(mip * 32u + ((coord.x + 3u * coord.y) & 15u)) * 0.125 + 0.25;
}

[numthreads(8, 8, 1)]
void main(uint2 pixel : SV_DispatchThreadID) {
    if (all(pixel < 32u)) mip0[pixel] = Pattern(pixel, 0u);
    if (all(pixel < 16u)) mip1[pixel] = Pattern(pixel, 1u);
    if (all(pixel < 8u)) mip2[pixel] = Pattern(pixel, 2u);
    if (all(pixel < 4u)) mip3[pixel] = Pattern(pixel, 3u);
    if (all(pixel < 2u)) mip4[pixel] = Pattern(pixel, 4u);
 }
