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
Texture2D<float4> shaftRadial : register(t1);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
SamplerState radialSampler : register(s1);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> sceneDepth : register(t2);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
SamplerState depthSampler : register(s2);
#ifdef __spirv__
[[vk::binding(3, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> sceneViewNormal : register(t3);
#ifdef __spirv__
[[vk::binding(3, 0), vk::combinedImageSampler]]
#endif
SamplerState normalSampler : register(s3);
#ifdef __spirv__
[[vk::binding(4, 0), vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> outputHdr : register(u4);

float3 Upsample(uint2 pixel, bool sky) {
    float2 p = ShaftUv(pixel) * float2(parameters.extents.zw) - 0.5;
    int2 origin = int2(floor(p));
    float2 f = frac(p);
    float4 value = 0.0;
    [unroll] for (int y = 0; y < 2; ++y) {
        [unroll] for (int x = 0; x < 2; ++x) {
            int2 halfPixel = clamp(origin + int2(x, y), 0, int2(parameters.extents.zw) - 1);
            float2 gatherUv = (2.0 * float2(halfPixel) + 1.0) / float2(parameters.extents.xy);
            // Clamp duplicates the actual final column/row for odd extents, so the
            // fraction still agrees with the mask's partial 2x2 footprint.
            const float4 coverage = sceneViewNormal.GatherAlpha(normalSampler, gatherUv);
            const float geometry = dot(step(0.5, coverage), 0.25);
            float w = (x == 0 ? 1.0 - f.x : f.x) * (y == 0 ? 1.0 - f.y : f.y) *
                      (sky ? 1.0 - geometry : geometry);
            const float4 radial = shaftRadial.Load(int3(halfPixel, 0));
            value += w * float4(sky ? radial.aaa : radial.rgb, 1.0);
        }
    }
    return value.a > 0.0 ? value.rgb / value.a : 0.0;
}

#ifdef DUCT_SPLIT_VIEW
#include "light_shaft_waterline.hlsli"
#endif
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= parameters.extents.xy))
        return;
    const float4 hdr = inputHdr.Load(int3(id.xy, 0));
    const bool sky = sceneViewNormal.Load(int3(id.xy, 0)).a < 0.5;
    float edge = ShaftEdge(id.xy);
#ifdef DUCT_SPLIT_VIEW
    edge*=1-nearCoverage.Load(int3(id.xy,0));
#endif
    float3 term;
    if (sky)
        term = -ShaftDonor(hdr.rgb, id.xy, edge);
    else
        term = ShaftReceiver(sceneDepth.Load(int3(id.xy, 0)), edge);
    float3 redistributed = 0.0;
    if (any(term != 0.0))
        redistributed = term * Upsample(id.xy, sky);
    outputHdr[id.xy] = float4(max(0.0, hdr.rgb + parameters.sunUvScale.z * redistributed), hdr.a);
}
