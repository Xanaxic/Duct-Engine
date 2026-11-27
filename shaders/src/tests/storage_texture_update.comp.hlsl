#ifdef __spirv__
[[vk::binding(0, 0), vk::image_format("r32ui")]]
#endif
RWTexture2D<uint> pixels : register(u0, space0);

struct Parameters { uint update; };
#ifdef __spirv__
[[vk::push_constant]]
#endif
ConstantBuffer<Parameters> parameters : register(b0, space1);

[numthreads(8, 8, 1)]
void main(uint2 pixel : SV_DispatchThreadID) {
    if (parameters.update != 0u)
        pixels[pixel] = pixels[pixel] * 5u + 11u;
    else
        pixels[pixel] = 0x01000000u + pixel.y * 8u + pixel.x;
}
