#ifdef __spirv__
[[vk::binding(0, 0), vk::image_format("r32ui")]]
#endif
RWTexture2DArray<uint> sourceLevel : register(u0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::image_format("r32ui")]]
#endif
RWTexture2DArray<uint> targetLevel : register(u1);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    uint2 size;
    uint layers;
    targetLevel.GetDimensions(size.x, size.y, layers);
    if (any(id.xy >= size)) return;
    const uint3 p = uint3(id.xy * 2, 0);
    targetLevel[id] = max(max(sourceLevel[p], sourceLevel[p + uint3(1, 0, 0)]),
                          max(sourceLevel[p + uint3(0, 1, 0)], sourceLevel[p + uint3(1, 1, 0)]));
}
