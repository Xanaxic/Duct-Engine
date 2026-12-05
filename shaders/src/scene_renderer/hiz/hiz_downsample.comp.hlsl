#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> sourceDepth : register(t0, space0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState sourceDepthSampler : register(s0, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::image_format("r32f")]]
#endif
RWTexture2D<float> targetLevel : register(u1, space0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    uint2 size, src;
    targetLevel.GetDimensions(size.x, size.y);
    if (any(id.xy >= size)) return;
    sourceDepth.GetDimensions(src.x, src.y);
    float result = 1;
    [unroll] for (uint y = 0; y < 2; ++y)
        [unroll] for (uint x = 0; x < 2; ++x) {
            uint2 p = 2 * id.xy + uint2(x, y);
            if (any(p >= src)) continue;
            result = min(result, sourceDepth.Load(int3(p, 0)));
        }
    targetLevel[id.xy] = result;
}
