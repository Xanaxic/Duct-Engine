#ifdef __spirv__
[[vk::binding(0, 0), vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> sourceLevel : register(u0, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> targetLevel : register(u1, space0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    uint2 size, src;
    targetLevel.GetDimensions(size.x, size.y);
    if (any(id.xy >= size)) return;
    sourceLevel.GetDimensions(src.x, src.y);
    float4 result = 0;
    [unroll] for (uint y = 0; y < 2; ++y)
        [unroll] for (uint x = 0; x < 2; ++x) {
            uint2 p = 2 * id.xy + uint2(x, y);
            p = min(p, src - 1);
            result += sourceLevel[p];
        }
    targetLevel[id.xy] = result * 0.25;
}
