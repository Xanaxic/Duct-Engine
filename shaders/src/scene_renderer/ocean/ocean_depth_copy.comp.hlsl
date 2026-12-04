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
RWTexture2D<float> opaqueDepth : register(u1, space0);

[numthreads(8, 8, 1)] void main(uint3 id : SV_DispatchThreadID) {
    uint w, h;
    opaqueDepth.GetDimensions(w, h);
    if (all(id.xy < uint2(w, h)))
        opaqueDepth[id.xy] = sourceDepth.Load(int3(id.xy, 0));
}
