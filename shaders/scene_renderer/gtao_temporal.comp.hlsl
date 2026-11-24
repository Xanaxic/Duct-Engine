#include "gtao_parameters.hlsli"

struct GtaoTemporalUniforms {
    float4x4 currInvRenderViewProjection;
    float4 prevViewZRow;
    uint4 extentFlags;
    float4 jitterDeltaUv;
};
#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
ConstantBuffer<GtaoTemporalUniforms> temporal : register(b0, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> spatialAO : register(t1, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
SamplerState spatialSampler : register(s1, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
Texture2D<float2> sceneMotion : register(t2, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
SamplerState motionSampler : register(s2, space0);
#ifdef __spirv__
[[vk::binding(3, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> sceneViewNormal : register(t3, space0);
#ifdef __spirv__
[[vk::binding(3, 0), vk::combinedImageSampler]]
#endif
SamplerState normalSampler : register(s3, space0);
#ifdef __spirv__
[[vk::binding(4, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> sceneDepth : register(t4, space0);
#ifdef __spirv__
[[vk::binding(4, 0), vk::combinedImageSampler]]
#endif
SamplerState sceneDepthSampler : register(s4, space0);
#ifdef __spirv__
[[vk::binding(5, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> workingDepth : register(t5, space0);
#ifdef __spirv__
[[vk::binding(5, 0), vk::combinedImageSampler]]
#endif
SamplerState workingDepthSampler : register(s5, space0);
#ifdef __spirv__
[[vk::binding(6, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> prevAoHistory : register(t6, space0);
#ifdef __spirv__
[[vk::binding(6, 0), vk::combinedImageSampler]]
#endif
SamplerState linearClamp : register(s6, space0);
#ifdef __spirv__
[[vk::binding(7, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> prevDepthHistory : register(t7, space0);
#ifdef __spirv__
[[vk::binding(7, 0), vk::combinedImageSampler]]
#endif
SamplerState pointClamp : register(s7, space0);
#ifdef __spirv__
[[vk::binding(8, 0), vk::image_format("r8")]]
#endif
RWTexture2D<float> sceneGtao : register(u8, space0);
#ifdef __spirv__
[[vk::binding(9, 0), vk::image_format("r8")]]
#endif
RWTexture2D<float> currAoHistory : register(u9, space0);
#ifdef __spirv__
[[vk::binding(10, 0), vk::image_format("r32f")]]
#endif
RWTexture2D<float> currDepthHistory : register(u10, space0);

float2 Neighbourhood(int2 p, float current) {
    float low = current, high = current, sum = 0.0, sumSq = 0.0, count = 0.0;
    [unroll] for (int y = -1; y <= 1; ++y) {
        [unroll] for (int x = -1; x <= 1; ++x) {
            const int2 q = p + int2(x, y);
            if (any(q < 0) || any(q >= int2(temporal.extentFlags.xy)) ||
                sceneViewNormal.Load(int3(q, 0)).a < 0.5)
                continue;
            const float tap = spatialAO.Load(int3(q, 0));
            low = min(low, tap);
            high = max(high, tap);
            sum += tap;
            sumSq += tap * tap;
            count += 1.0;
        }
    }
    const float mean = sum / count;
    const float spread = 1.5 * sqrt(max(sumSq / count - mean * mean, 0.0));
    return float2(max(low, mean - spread), min(high, mean + spread));
}

float Accumulate(int2 p, float current) {
    const float2 extent = float2(temporal.extentFlags.xy);
    const float2 currUv = (float2(p) + 0.5) / extent;
    const float2 velocity = sceneMotion.Load(int3(p, 0));
    // Unlike resolved HDR color, depth/AO history is on the previous raster's sample grid.
    const float2 prevUv = currUv - velocity + temporal.jitterDeltaUv.xy;
    if (!all(isfinite(prevUv)) || any(prevUv < 0.0) || any(prevUv >= 1.0))
        return current;
    const float4 worldH = mul(temporal.currInvRenderViewProjection,
                              float4(currUv * 2.0 - 1.0, sceneDepth.Load(int3(p, 0)), 1.0));
    if (!all(isfinite(worldH)) || abs(worldH.w) <= 1e-6)
        return current;
    const float expected = dot(temporal.prevViewZRow, float4(worldH.xyz / worldH.w, 1.0));
    const float prevDepth = prevDepthHistory.SampleLevel(pointClamp, prevUv, 0);
    if (!isfinite(expected) || expected <= 0.0 || !isfinite(prevDepth) || prevDepth <= 0.0)
        return current;
    const float relDiff = abs(expected - prevDepth) / max(max(expected, prevDepth), 1e-4);
    const float depthWeight = saturate(1.0 - relDiff / 0.05);
    const float prevAO = prevAoHistory.SampleLevel(linearClamp, prevUv, 0);
    if (depthWeight <= 0.0 || !isfinite(prevAO))
        return current;
    const float2 bounds = Neighbourhood(p, current);
    const float motionWeight = lerp(1.0, 0.7, saturate(length(velocity * extent) / 8.0));
    return QuantizeGtaoUNorm(lerp(current, clamp(prevAO, bounds.x, bounds.y),
                                 0.875 * depthWeight * motionWeight));
}

[numthreads(8, 8, 1)]
void main(uint2 pixel : SV_DispatchThreadID) {
    if (any(pixel >= temporal.extentFlags.xy))
        return;
    float ao = 1.0, depth = 0.0;
    const int3 coords = int3(pixel, 0);
    if (sceneViewNormal.Load(coords).a >= 0.5) {
        const float z = workingDepth.Load(coords);
        depth = isfinite(z) ? z : 0.0;
        ao = spatialAO.Load(coords);
        if (temporal.extentFlags.z != 0u && depth > 0.0)
            ao = Accumulate(int2(pixel), ao);
    }
    sceneGtao[pixel] = ao;
    currAoHistory[pixel] = ao;
    currDepthHistory[pixel] = depth;
}
