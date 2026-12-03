// A texture's mips remain in UAV state while this pass downsamples them.
#ifdef __spirv__
[[vk::binding(0, 0), vk::image_format("rgba32f")]]
#endif
RWTexture2DArray<float4> sourceLevel : register(u0, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::image_format("rgba32f")]]
#endif
RWTexture2DArray<float4> targetLevel : register(u1, space0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    uint width, height, layers;
    targetLevel.GetDimensions(width, height, layers);
    if (any(id.xy >= uint2(width, height))) return;
    const uint3 p = uint3(id.xy * 2, id.z);
    targetLevel[id] = (sourceLevel[p] + sourceLevel[p + uint3(1,0,0)]
                     + sourceLevel[p + uint3(0,1,0)] + sourceLevel[p + uint3(1,1,0)]) * 0.25;
}
