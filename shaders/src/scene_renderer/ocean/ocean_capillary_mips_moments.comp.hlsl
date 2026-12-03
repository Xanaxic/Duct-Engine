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
    uint2 extent;
    targetLevel.GetDimensions(extent.x, extent.y);
    if (any(id.xy >= extent)) return;
    const uint2 p = id.xy * 2;
    targetLevel[id.xy] = 0.25 * (sourceLevel[p] + sourceLevel[p + uint2(1, 0)]
                              + sourceLevel[p + uint2(0, 1)] + sourceLevel[p + uint2(1, 1)]);
}
