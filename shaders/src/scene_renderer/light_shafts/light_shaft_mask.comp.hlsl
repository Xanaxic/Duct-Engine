#include "light_shaft_parameters.hlsli"

#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> inputHdr : register(t0);
#ifdef __spirv__
[[vk::binding(0, 0), vk::combinedImageSampler]]
#endif
SamplerState hdrSampler : register(s0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> sceneDepth : register(t1);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
SamplerState depthSampler : register(s1);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> sceneViewNormal : register(t2);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
SamplerState normalSampler : register(s2);
#ifdef __spirv__
[[vk::binding(3, 0), vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> shaftMask : register(u3);

#ifdef DUCT_SPLIT_VIEW
#include "light_shaft_waterline.hlsli"
#endif
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= parameters.extents.zw))
        return;
    float4 total = 0.0;
    uint2 origin = 2u * id.xy;
    uint2 footprint = min(2u, parameters.extents.xy - origin);
    [unroll] for (uint y = 0; y < 2; ++y) {
        [unroll] for (uint x = 0; x < 2; ++x) {
            if (x >= footprint.x || y >= footprint.y)
                continue;
            uint2 pixel = origin + uint2(x, y);
            float edge = ShaftEdge(pixel);
#ifdef DUCT_SPLIT_VIEW
            edge *= 1-nearCoverage.Load(int3(pixel,0));
#endif
            if (sceneViewNormal.Load(int3(pixel, 0)).a < 0.5)
                total.rgb += ShaftDonor(inputHdr.Load(int3(pixel, 0)).rgb, pixel, edge);
            else
                total.a += ShaftReceiver(sceneDepth.Load(int3(pixel, 0)), edge);
        }
    }
    shaftMask[id.xy] = total / float(footprint.x * footprint.y);
}
