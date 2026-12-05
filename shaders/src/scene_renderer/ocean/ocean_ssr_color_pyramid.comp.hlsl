#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> sourceDepth : register(t0, space0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState sourceDepthSampler : register(s0, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> sourceColor : register(t2, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
SamplerState sourceColorSampler : register(s2, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> targetLevel : register(u1, space0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    uint2 size, src;
    targetLevel.GetDimensions(size.x, size.y);
    if (any(id.xy >= size)) return;
    sourceDepth.GetDimensions(src.x, src.y);
    float4 result = 0;
    [unroll] for (uint y = 0; y < 2; ++y)
        [unroll] for (uint x = 0; x < 2; ++x) {
            uint2 p = 2 * id.xy + uint2(x, y);
            if (any(p >= src)) continue;
            if (sourceDepth.Load(int3(p, 0)) < 1.0 - 1e-6)
                result += float4(sourceColor.Load(int3(p, 0)).rgb, 1);
        }
    targetLevel[id.xy] = result * 0.25;
}
